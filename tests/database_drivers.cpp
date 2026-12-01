/// Tests for multi-driver database abstraction:
///   - AbstractConnection interface (via SQLite)
///   - QueryBuilder with AbstractConnection
///   - DatabaseManager connection factory
///   - MySQLConnection and PgConnection wire-protocol helpers
///   - Connect-failure throws DatabaseError (no live servers required)
#include <caramel/database/abstract_connection.hpp>
#include <caramel/database/connection.hpp>
#include <caramel/database/database_manager.hpp>
#include <caramel/database/drivers/mysql.hpp>
#include <caramel/database/drivers/pgsql.hpp>
#include <caramel/database/query_builder.hpp>
#include <caramel/database/row.hpp>

#include <cassert>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

using namespace caramel::db;

// -------------------------------------------------------------------------
// Helpers
// -------------------------------------------------------------------------
static int passed = 0;
static int failed = 0;

#define TEST(name, body)                                            \
    do {                                                             \
        std::cout << "  " << (name) << " ... " << std::flush;       \
        try {                                                         \
            body;                                                     \
            std::cout << "PASS\n";                                   \
            ++passed;                                                 \
        } catch (const std::exception &e) {                          \
            std::cout << "FAIL: " << e.what() << "\n";              \
            ++failed;                                                 \
        }                                                             \
    } while (false)

// -------------------------------------------------------------------------
// 1. AbstractConnection via SQLite (polymorphic usage)
// -------------------------------------------------------------------------
static void test_abstract_via_sqlite() {
    std::cout << "\n[AbstractConnection via SQLite]\n";

    Connection sqlite_conn(":memory:");
    AbstractConnection &conn = sqlite_conn; // polymorphic reference

    TEST("driver_name == sqlite", {
        assert(conn.driver_name() == "sqlite");
    });

    TEST("placeholder returns ?", {
        assert(conn.placeholder(1) == "?");
        assert(conn.placeholder(5) == "?");
    });

    TEST("execute DDL", {
        conn.execute("CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)");
    });

    TEST("insert and select via abstract interface", {
        conn.insert("INSERT INTO t (name) VALUES (?)", {Value{std::string("alice")}});
        auto rows = conn.select("SELECT name FROM t");
        assert(rows.size() == 1);
        assert(as_text(rows[0]["name"]) == "alice");
    });

    TEST("select_one returns nullopt when empty", {
        auto row = conn.select_one("SELECT * FROM t WHERE name = ?",
                                   {Value{std::string("nobody")}});
        assert(!row.has_value());
    });

    TEST("exists returns true/false", {
        assert(conn.exists("SELECT 1 FROM t WHERE name = ?",
                           {Value{std::string("alice")}}));
        assert(!conn.exists("SELECT 1 FROM t WHERE name = ?",
                            {Value{std::string("bob")}}));
    });

    TEST("transaction commit", {
        conn.transaction([&] {
            conn.execute("INSERT INTO t (name) VALUES (?)", {Value{std::string("bob")}});
        });
        auto rows = conn.select("SELECT COUNT(*) AS n FROM t");
        assert(as_int(rows[0]["n"]) == 2);
    });

    TEST("transaction rollback on exception", {
        try {
            conn.transaction([&] {
                conn.execute("INSERT INTO t (name) VALUES (?)", {Value{std::string("charlie")}});
                throw std::runtime_error("abort");
            });
        } catch (...) {}
        auto rows = conn.select("SELECT COUNT(*) AS n FROM t");
        assert(as_int(rows[0]["n"]) == 2); // charlie not inserted
    });
}

// -------------------------------------------------------------------------
// 2. QueryBuilder with AbstractConnection
// -------------------------------------------------------------------------
static void test_query_builder_abstract() {
    std::cout << "\n[QueryBuilder with AbstractConnection]\n";

    Connection sqlite_conn(":memory:");
    AbstractConnection &conn = sqlite_conn;
    conn.execute("CREATE TABLE users (id INTEGER PRIMARY KEY, name TEXT, age INTEGER)");

    QueryBuilder qb(conn, "users");

    TEST("insert via QueryBuilder returns rowid", {
        int64_t id = qb.insert({{"name", Value{std::string("alice")}},
                                 {"age",  Value{int64_t{30}}}});
        assert(id == 1);
    });

    TEST("select all", {
        auto rows = QueryBuilder(conn, "users").get();
        assert(rows.size() == 1);
        assert(as_text(rows[0]["name"]) == "alice");
    });

    TEST("where column=value", {
        // Insert another user
        QueryBuilder(conn, "users").insert({{"name", Value{std::string("bob")}},
                                            {"age",  Value{int64_t{25}}}});
        auto rows = QueryBuilder(conn, "users")
            .where("name", Value{std::string("alice")})
            .get();
        assert(rows.size() == 1);
    });

    TEST("count", {
        int64_t n = QueryBuilder(conn, "users").count();
        assert(n == 2);
    });

    TEST("order_by and limit", {
        auto rows = QueryBuilder(conn, "users")
            .order_by("age", false) // DESC
            .limit(1)
            .get();
        assert(rows.size() == 1);
        assert(as_text(rows[0]["name"]) == "alice"); // age 30 > 25
    });

    TEST("update", {
        QueryBuilder(conn, "users")
            .where("name", Value{std::string("alice")})
            .update({{"age", Value{int64_t{31}}}});
        auto row = QueryBuilder(conn, "users")
            .where("name", Value{std::string("alice")})
            .first();
        assert(row.has_value());
        assert(as_int((*row)["age"]) == 31);
    });

    TEST("delete", {
        QueryBuilder(conn, "users")
            .where("name", Value{std::string("bob")})
            .delete_();
        int64_t n = QueryBuilder(conn, "users").count();
        assert(n == 1);
    });

    TEST("table() factory with AbstractConnection", {
        auto qb2 = table(conn, "users");
        assert(qb2.count() == 1);
    });

    TEST("table() factory with concrete Connection (backward compat)", {
        auto qb3 = table(sqlite_conn, "users");
        assert(qb3.count() == 1);
    });
}

// -------------------------------------------------------------------------
// 3. DatabaseManager
// -------------------------------------------------------------------------
static void test_database_manager() {
    std::cout << "\n[DatabaseManager]\n";

    TEST("SQLite connection via manager", {
        DatabaseManager mgr;
        mgr.add_connection("default", {.driver = "sqlite", .database = ":memory:"});
        auto &conn = mgr.connection();
        assert(conn.driver_name() == "sqlite");
        conn.execute("CREATE TABLE x (v INTEGER)");
        conn.execute("INSERT INTO x VALUES (42)");
        auto rows = conn.select("SELECT v FROM x");
        assert(as_int(rows[0]["v"]) == 42);
    });

    TEST("connection() is cached (same object)", {
        DatabaseManager mgr;
        mgr.add_connection("default", {.driver = "sqlite", .database = ":memory:"});
        auto &c1 = mgr.connection();
        auto &c2 = mgr.connection();
        assert(&c1 == &c2);
    });

    TEST("named connection", {
        DatabaseManager mgr;
        mgr.add_connection("a", {.driver = "sqlite", .database = ":memory:"});
        mgr.add_connection("b", {.driver = "sqlite", .database = ":memory:"});
        auto &ca = mgr.connection("a");
        auto &cb = mgr.connection("b");
        assert(&ca != &cb);
        assert(ca.driver_name() == "sqlite");
        assert(cb.driver_name() == "sqlite");
    });

    TEST("set_default changes default connection", {
        DatabaseManager mgr;
        mgr.add_connection("primary", {.driver = "sqlite", .database = ":memory:"});
        mgr.set_default("primary");
        auto &conn = mgr.connection();
        assert(conn.driver_name() == "sqlite");
    });

    TEST("unknown driver throws DatabaseError", {
        DatabaseManager mgr;
        mgr.add_connection("bad", {.driver = "oracle"});
        bool threw = false;
        try { mgr.connection("bad"); }
        catch (const DatabaseError &) { threw = true; }
        assert(threw);
    });

    TEST("unconfigured connection throws DatabaseError", {
        DatabaseManager mgr;
        bool threw = false;
        try { mgr.connection("missing"); }
        catch (const DatabaseError &) { threw = true; }
        assert(threw);
    });

    TEST("disconnect re-creates connection", {
        DatabaseManager mgr;
        mgr.add_connection("default", {.driver = "sqlite", .database = ":memory:"});
        auto &c1 = mgr.connection();
        (void)c1;
        mgr.disconnect();
        auto &c2 = mgr.connection(); // new connection
        assert(c2.driver_name() == "sqlite");
    });
}

// -------------------------------------------------------------------------
// 4. MySQL connection-refused throws DatabaseError
// -------------------------------------------------------------------------
static void test_mysql_connect_failure() {
    std::cout << "\n[MySQLConnection connect failure]\n";

    TEST("throws DatabaseError when no server on port 1", {
        MySQLConfig cfg;
        cfg.host = "127.0.0.1";
        cfg.port = 1; // almost certainly closed
        bool threw = false;
        try { MySQLConnection conn(std::move(cfg)); }
        catch (const DatabaseError &) { threw = true; }
        assert(threw);
    });
}

// -------------------------------------------------------------------------
// 5. PostgreSQL connection-refused throws DatabaseError
// -------------------------------------------------------------------------
static void test_pgsql_connect_failure() {
    std::cout << "\n[PgConnection connect failure]\n";

    TEST("throws DatabaseError when no server on port 1", {
        PgConfig cfg;
        cfg.host = "127.0.0.1";
        cfg.port = 1;
        bool threw = false;
        try { PgConnection conn(std::move(cfg)); }
        catch (const DatabaseError &) { threw = true; }
        assert(threw);
    });
}

// -------------------------------------------------------------------------
// 6. Value helpers across drivers
// -------------------------------------------------------------------------
static void test_value_helpers() {
    std::cout << "\n[Value helpers]\n";

    TEST("as_text converts int to string", {
        Value v = int64_t{42};
        assert(as_text(v) == "42");
    });

    TEST("as_int parses string", {
        Value v = std::string{"123"};
        assert(as_int(v) == 123);
    });

    TEST("is_null for nullptr_t", {
        Value v = nullptr;
        assert(is_null(v));
    });

    TEST("Row[string] throws on missing column", {
        std::vector<std::string> cols = {"a"};
        std::vector<Value> vals = {Value{int64_t{1}}};
        Row r(cols, vals);
        bool threw = false;
        try { (void)r["missing"]; }
        catch (const std::out_of_range &) { threw = true; }
        assert(threw);
    });
}

// -------------------------------------------------------------------------
// main
// -------------------------------------------------------------------------
int main() {
    std::cout << "=== database_drivers_unit ===\n";

    test_abstract_via_sqlite();
    test_query_builder_abstract();
    test_database_manager();
    test_mysql_connect_failure();
    test_pgsql_connect_failure();
    test_value_helpers();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
