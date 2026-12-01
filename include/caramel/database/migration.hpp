#pragma once
#include <caramel/database/connection.hpp>
#include <caramel/database/schema.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::db {

// ---------------------------------------------------------------------------
// Migration base class — subclass and override up()/down()
// ---------------------------------------------------------------------------
class Migration {
  public:
    virtual ~Migration() = default;
    // The name uniquely identifies this migration (e.g. "2024_01_create_users").
    virtual std::string name() const = 0;
    virtual void up(Connection &conn)   = 0;
    virtual void down(Connection &conn) = 0;
};

// ---------------------------------------------------------------------------
// Migrator: runs pending migrations, rolls back, tracks state in DB
// ---------------------------------------------------------------------------
class Migrator {
  public:
    explicit Migrator(Connection &conn) : conn_(conn) {
        ensure_migrations_table();
    }

    // Register a migration. Call before run() / rollback().
    Migrator &add(std::unique_ptr<Migration> m) {
        migrations_.push_back(std::move(m));
        return *this;
    }

    // Template helper: add<MyMigration>()
    template <class M, class... Args>
    Migrator &add(Args &&...args) {
        return add(std::make_unique<M>(std::forward<Args>(args)...));
    }

    // Run all pending (un-run) migrations in registration order.
    // Returns the count of migrations actually executed.
    int run() {
        int executed = 0;
        for (const auto &m : migrations_) {
            if (!was_run(m->name())) {
                conn_.transaction([&] {
                    m->up(conn_);
                    record_run(m->name());
                });
                ++executed;
            }
        }
        return executed;
    }

    // Roll back the last `steps` batches (default 1 = last migration run).
    // Returns the count of migrations rolled back.
    int rollback(int steps = 1) {
        auto ran = ran_migrations(); // ordered oldest-first
        int rolled = 0;
        // Roll back from newest to oldest
        for (int i = static_cast<int>(ran.size()) - 1;
             i >= 0 && rolled < steps; --i, ++rolled) {
            const std::string &mname = ran[static_cast<std::size_t>(i)];
            auto *m = find(mname);
            if (!m) throw std::runtime_error("Cannot rollback unknown migration: " + mname);
            conn_.transaction([&] {
                m->down(conn_);
                remove_record(mname);
            });
        }
        return rolled;
    }

    // Reset: roll back all migrations in reverse order.
    void reset() {
        rollback(static_cast<int>(ran_migrations().size()));
    }

    // Returns names of migrations that have been run, oldest first.
    std::vector<std::string> ran_migrations() {
        auto rows = conn_.select(
            "SELECT name FROM caramel_migrations ORDER BY ran_at ASC");
        std::vector<std::string> names;
        for (const auto &r : rows)
            names.push_back(r.text("name"));
        return names;
    }

    // Returns names of pending (not-yet-run) migrations in registration order.
    std::vector<std::string> pending_migrations() {
        auto ran = ran_migrations();
        std::vector<std::string> pending;
        for (const auto &m : migrations_) {
            bool found = false;
            for (const auto &r : ran)
                if (r == m->name()) { found = true; break; }
            if (!found) pending.push_back(m->name());
        }
        return pending;
    }

  private:
    void ensure_migrations_table() {
        conn_.execute(R"(
            CREATE TABLE IF NOT EXISTS caramel_migrations (
                id     INTEGER PRIMARY KEY AUTOINCREMENT,
                name   TEXT NOT NULL UNIQUE,
                ran_at TEXT NOT NULL DEFAULT (datetime('now'))
            )
        )");
    }

    bool was_run(const std::string &name) {
        return conn_.exists("SELECT 1 FROM caramel_migrations WHERE name=?", {name});
    }

    void record_run(const std::string &name) {
        conn_.execute("INSERT INTO caramel_migrations (name) VALUES (?)", {name});
    }

    void remove_record(const std::string &name) {
        conn_.execute("DELETE FROM caramel_migrations WHERE name=?", {name});
    }

    Migration *find(const std::string &name) {
        for (const auto &m : migrations_)
            if (m->name() == name) return m.get();
        return nullptr;
    }

    Connection &conn_;
    std::vector<std::unique_ptr<Migration>> migrations_;
};

} // namespace caramel::db
