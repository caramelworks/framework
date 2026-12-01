#include <caramel/database/connection.hpp>
#include <caramel/database/query_builder.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
} // namespace

int main() {
    try {
        caramel::db::Connection conn(":memory:");

        // --- DDL ---
        conn.execute(R"(
            CREATE TABLE users (
                id    INTEGER PRIMARY KEY AUTOINCREMENT,
                name  TEXT    NOT NULL,
                score REAL    DEFAULT 0.0,
                meta  BLOB
            )
        )");

        // --- INSERT via execute ---
        conn.execute("INSERT INTO users (name, score) VALUES (?, ?)",
                     {std::string("Alice"), 9.5});
        conn.execute("INSERT INTO users (name, score) VALUES (?, ?)",
                     {std::string("Bob"), 7.0});
        conn.execute("INSERT INTO users (name, score) VALUES (?, ?)",
                     {std::string("Charlie"), 8.0});

        // --- SELECT all ---
        {
            auto rows = conn.select("SELECT * FROM users ORDER BY id");
            require(rows.size() == 3, "select count");
            require(rows[0].text("name") == "Alice", "row 0 name");
            require(rows[1].integer("id") == 2, "row 1 id");
        }

        // --- select_one ---
        {
            auto row = conn.select_one("SELECT * FROM users WHERE name = ?",
                                       {std::string("Bob")});
            require(row.has_value(), "select_one found");
            require(row->real("score") > 6.9, "select_one score");
        }
        {
            auto row = conn.select_one("SELECT * FROM users WHERE name = ?",
                                       {std::string("Nobody")});
            require(!row.has_value(), "select_one not found");
        }

        // --- insert() returns rowid ---
        {
            auto id = conn.insert("INSERT INTO users (name, score) VALUES (?, ?)",
                                   {std::string("Dave"), 6.5});
            require(id == 4, "insert rowid");
        }

        // --- exists ---
        {
            require(conn.exists("SELECT 1 FROM users WHERE name = ?", {std::string("Alice")}),
                    "exists true");
            require(!conn.exists("SELECT 1 FROM users WHERE name = ?", {std::string("Nobody")}),
                    "exists false");
        }

        // --- NULL values ---
        {
            conn.execute("INSERT INTO users (name, score, meta) VALUES (?, ?, ?)",
                         {std::string("Eve"), 5.0, nullptr});
            auto row = conn.select_one("SELECT * FROM users WHERE name = 'Eve'");
            require(row.has_value(), "null row found");
            require(row->is_null("meta"), "null column is null");
        }

        // --- Transaction commit ---
        {
            conn.transaction([&] {
                conn.execute("INSERT INTO users (name, score) VALUES (?, ?)",
                             {std::string("Frank"), 4.0});
            });
            require(conn.exists("SELECT 1 FROM users WHERE name = 'Frank'"),
                    "transaction commit");
        }

        // --- Transaction rollback on exception ---
        {
            try {
                conn.transaction([&] {
                    conn.execute("INSERT INTO users (name, score) VALUES (?, ?)",
                                 {std::string("Rollback"), 0.0});
                    throw std::runtime_error("forced rollback");
                });
            } catch (const std::runtime_error &) {
                // expected
            }
            require(!conn.exists("SELECT 1 FROM users WHERE name = 'Rollback'"),
                    "transaction rollback");
        }

        // --- QueryBuilder: get / count / first ---
        {
            auto rows = caramel::db::table(conn, "users")
                            .where("score", 9.5)
                            .get();
            require(rows.size() == 1, "qb where get");
            require(rows[0].text("name") == "Alice", "qb where value");

            auto cnt = caramel::db::table(conn, "users").count();
            require(cnt == 6, "qb count total");

            using V = caramel::db::Value;
            auto filtered_cnt = caramel::db::table(conn, "users")
                                    .where("score > ?", std::vector<V>{7.5})
                                    .count();
            require(filtered_cnt == 2, "qb count filtered"); // Alice=9.5, Charlie=8.0
        }

        // --- QueryBuilder: order_by / limit / offset ---
        {
            auto rows = caramel::db::table(conn, "users")
                            .order_by("score", false) // DESC
                            .limit(2)
                            .get();
            require(rows.size() == 2, "qb limit");
            require(rows[0].text("name") == "Alice", "qb order desc first");

            auto skipped = caramel::db::table(conn, "users")
                               .order_by("id")
                               .limit(2)
                               .offset(2)
                               .get();
            require(skipped.size() == 2, "qb offset");
            require(skipped[0].text("name") == "Charlie", "qb offset first");
        }

        // --- QueryBuilder: first ---
        {
            auto row = caramel::db::table(conn, "users")
                           .order_by("score", false)
                           .first();
            require(row.has_value(), "qb first has value");
            require(row->text("name") == "Alice", "qb first name");
        }

        // --- QueryBuilder: exists ---
        {
            require(caramel::db::table(conn, "users").where("name", std::string("Bob")).exists(),
                    "qb exists true");
            require(!caramel::db::table(conn, "users").where("name", std::string("Nobody")).exists(),
                    "qb exists false");
        }

        // --- QueryBuilder: insert ---
        {
            auto id = caramel::db::table(conn, "users")
                          .insert({{"name", std::string("Grace")}, {"score", 8.5}});
            require(id > 0, "qb insert rowid");
            auto row = caramel::db::table(conn, "users").where("name", std::string("Grace")).first();
            require(row.has_value() && row->real("score") > 8.0, "qb insert verify");
        }

        // --- QueryBuilder: update ---
        {
            caramel::db::table(conn, "users")
                .where("name", std::string("Bob"))
                .update({{"score", 10.0}});
            auto row = caramel::db::table(conn, "users").where("name", std::string("Bob")).first();
            require(row.has_value() && row->real("score") > 9.9, "qb update verify");
        }

        // --- QueryBuilder: delete ---
        {
            caramel::db::table(conn, "users").where("name", std::string("Grace")).delete_();
            require(!caramel::db::table(conn, "users").where("name", std::string("Grace")).exists(),
                    "qb delete verify");
        }

        // --- QueryBuilder: select specific columns ---
        {
            auto rows = caramel::db::table(conn, "users")
                            .select({"name", "score"})
                            .where("name", std::string("Alice"))
                            .get();
            require(rows.size() == 1, "qb select cols");
            require(rows[0].has("name") && rows[0].has("score"), "qb select col names");
            require(!rows[0].has("id"), "qb select excluded col");
        }

        // --- Invalid SQL throws DatabaseError ---
        {
            bool threw = false;
            try {
                conn.execute("NOT VALID SQL");
            } catch (const caramel::db::DatabaseError &) {
                threw = true;
            }
            require(threw, "invalid sql throws DatabaseError");
        }

        std::cout << "database: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
