#include <caramel/database/migration.hpp>
#include <caramel/database/query_builder.hpp>
#include <caramel/database/schema.hpp>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char *msg) {
    if (!condition) throw std::runtime_error(msg);
}
namespace db = caramel::db;

// --- Example migrations ---
struct CreateUsers : db::Migration {
    std::string name() const override { return "2024_01_create_users"; }
    void up(db::Connection &conn) override {
        db::Schema::create(conn, "users", [](db::Blueprint &t) {
            t.id();
            t.string("name").not_null();
            t.string("email").unique().not_null();
            t.real("score").default_value("0.0");
            t.boolean("active").default_value(1L);
            t.timestamps();
            t.soft_deletes();
        });
    }
    void down(db::Connection &conn) override {
        db::Schema::drop_if_exists(conn, "users");
    }
};

struct CreatePosts : db::Migration {
    std::string name() const override { return "2024_02_create_posts"; }
    void up(db::Connection &conn) override {
        db::Schema::create(conn, "posts", [](db::Blueprint &t) {
            t.id();
            t.foreign_id("user_id").not_null();
            t.string("title").not_null();
            t.long_text("body");
            t.index({"user_id"}, "posts_user_idx");
            t.timestamps();
        });
    }
    void down(db::Connection &conn) override {
        db::Schema::drop_if_exists(conn, "posts");
    }
};
} // namespace

int main() {
    try {
        db::Connection conn(":memory:");

        // ----------------------------------------------------------------
        // Schema::create — basic table creation
        // ----------------------------------------------------------------
        {
            db::Schema::create(conn, "products", [](db::Blueprint &t) {
                t.id();
                t.string("name").not_null();
                t.real("price").default_value("0.0");
                t.boolean("available").default_value(1L);
                t.blob("thumbnail");
                t.timestamps();
            });
            require(db::Schema::has_table(conn, "products"), "products table exists");
            require(db::Schema::has_column(conn, "products", "name"), "products.name exists");
            require(db::Schema::has_column(conn, "products", "created_at"), "products.created_at");
            require(!db::Schema::has_column(conn, "products", "ghost"), "ghost col absent");
        }

        // ----------------------------------------------------------------
        // Insert + select via QueryBuilder after Schema::create
        // ----------------------------------------------------------------
        {
            auto id = db::table(conn, "products").insert({
                {"name", std::string("Widget")},
                {"price", 9.99}
            });
            require(id == 1, "first insert rowid");
            auto row = db::table(conn, "products").where("name", std::string("Widget")).first();
            require(row.has_value(), "widget found");
            require(row->real("price") > 9.0, "widget price");
        }

        // ----------------------------------------------------------------
        // Schema::drop_if_exists — idempotent
        // ----------------------------------------------------------------
        {
            db::Schema::drop_if_exists(conn, "products");
            require(!db::Schema::has_table(conn, "products"), "products dropped");
            db::Schema::drop_if_exists(conn, "products"); // should not throw
        }

        // ----------------------------------------------------------------
        // Schema::add_column (ALTER TABLE)
        // ----------------------------------------------------------------
        {
            db::Schema::create(conn, "tags", [](db::Blueprint &t) {
                t.id();
                t.string("label").not_null();
            });
            db::Schema::add_column(conn, "tags", [](db::Blueprint &t) {
                t.integer("priority").default_value(0L);
            });
            require(db::Schema::has_column(conn, "tags", "priority"), "added column exists");
            conn.execute("INSERT INTO tags (label, priority) VALUES (?, ?)",
                         {std::string("urgent"), int64_t(10)});
            auto row = db::table(conn, "tags").first();
            require(row.has_value() && row->integer("priority") == 10, "added column value");
            db::Schema::drop(conn, "tags");
        }

        // ----------------------------------------------------------------
        // Schema::rename
        // ----------------------------------------------------------------
        {
            db::Schema::create(conn, "old_name", [](db::Blueprint &t) { t.id(); });
            db::Schema::rename(conn, "old_name", "new_name");
            require(!db::Schema::has_table(conn, "old_name"), "old name gone");
            require(db::Schema::has_table(conn, "new_name"), "new name exists");
            db::Schema::drop(conn, "new_name");
        }

        // ----------------------------------------------------------------
        // Indexes — unique and plain
        // ----------------------------------------------------------------
        {
            db::Schema::create(conn, "idx_test", [](db::Blueprint &t) {
                t.id();
                t.string("code").unique();      // column-level unique
                t.string("cat");
                t.integer("rank");
                t.unique_index({"cat", "rank"}, "idx_test_cat_rank");
            });
            conn.execute("INSERT INTO idx_test (code, cat, rank) VALUES (?,?,?)",
                         {std::string("A"), std::string("x"), int64_t(1)});
            // Duplicate unique column should throw
            bool dup_threw = false;
            try {
                conn.execute("INSERT INTO idx_test (code, cat, rank) VALUES (?,?,?)",
                             {std::string("A"), std::string("y"), int64_t(2)});
            } catch (const db::DatabaseError &) { dup_threw = true; }
            require(dup_threw, "unique column rejects duplicate");
            // Duplicate composite unique should throw
            bool comp_threw = false;
            try {
                conn.execute("INSERT INTO idx_test (code, cat, rank) VALUES (?,?,?)",
                             {std::string("B"), std::string("x"), int64_t(1)});
            } catch (const db::DatabaseError &) { comp_threw = true; }
            require(comp_threw, "unique index rejects duplicate composite");
            db::Schema::drop(conn, "idx_test");
        }

        // ----------------------------------------------------------------
        // Migrator: run, pending, rollback, reset
        // ----------------------------------------------------------------
        {
            db::Connection mconn(":memory:");
            db::Migrator migrator(mconn);
            migrator.add<CreateUsers>();
            migrator.add<CreatePosts>();

            // Both pending initially
            require(migrator.pending_migrations().size() == 2, "2 pending");
            require(migrator.ran_migrations().empty(), "none ran");

            // Run all
            int n = migrator.run();
            require(n == 2, "ran 2 migrations");
            require(db::Schema::has_table(mconn, "users"), "users table created");
            require(db::Schema::has_table(mconn, "posts"), "posts table created");
            require(migrator.pending_migrations().empty(), "no pending after run");
            require(migrator.ran_migrations().size() == 2, "2 ran");

            // Run again — idempotent, 0 new executions
            require(migrator.run() == 0, "run idempotent");

            // Insert a user to verify table is functional
            auto uid = db::table(mconn, "users").insert({
                {"name", std::string("Alice")},
                {"email", std::string("alice@example.com")}
            });
            require(uid == 1, "user insert rowid");

            // Rollback last 1
            int rb = migrator.rollback(1);
            require(rb == 1, "rolled back 1");
            require(!db::Schema::has_table(mconn, "posts"), "posts rolled back");
            require(db::Schema::has_table(mconn, "users"), "users still exists");
            require(migrator.ran_migrations().size() == 1, "1 still ran");

            // Re-run restores posts
            migrator.run();
            require(db::Schema::has_table(mconn, "posts"), "posts restored");

            // Reset rolls back all
            migrator.reset();
            require(!db::Schema::has_table(mconn, "users"), "users reset");
            require(!db::Schema::has_table(mconn, "posts"), "posts reset");
            require(migrator.ran_migrations().empty(), "all reset");
        }

        // ----------------------------------------------------------------
        // Migrator: transaction rollback on migration failure
        // ----------------------------------------------------------------
        {
            struct BadMigration : db::Migration {
                std::string name() const override { return "bad"; }
                void up(db::Connection &conn) override {
                    conn.execute("CREATE TABLE should_disappear (id INTEGER PRIMARY KEY)");
                    conn.execute("THIS IS NOT VALID SQL"); // triggers exception
                }
                void down(db::Connection &) override {}
            };
            db::Connection bconn(":memory:");
            db::Migrator bm(bconn);
            bm.add<BadMigration>();
            bool threw = false;
            try { bm.run(); } catch (const db::DatabaseError &) { threw = true; }
            require(threw, "bad migration throws");
            // Table should not exist — transaction rolled back
            require(!db::Schema::has_table(bconn, "should_disappear"), "bad migration rolled back");
            require(bm.ran_migrations().empty(), "bad migration not recorded");
        }

        std::cout << "schema: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
