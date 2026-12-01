#pragma once
#include <caramel/database/row.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct sqlite3; // forward declare; consumer need not include sqlite3.h

namespace caramel::db {

class DatabaseError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// A RAII SQLite connection supporting prepared statements and transactions.
class Connection {
  public:
    // Open an SQLite database. Use ":memory:" for in-memory database.
    explicit Connection(const std::string &path);
    ~Connection();
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;
    Connection(Connection &&) noexcept;
    Connection &operator=(Connection &&) noexcept;

    // Execute a statement that returns no rows (DDL, INSERT, UPDATE, DELETE).
    void execute(const std::string &sql,
                 const std::vector<Value> &bindings = {});

    // Execute a SELECT and return all matching rows.
    std::vector<Row> select(const std::string &sql,
                            const std::vector<Value> &bindings = {});

    // Execute a SELECT and return the first row, if any.
    std::optional<Row> select_one(const std::string &sql,
                                  const std::vector<Value> &bindings = {});

    // Execute an INSERT and return the last inserted rowid.
    int64_t insert(const std::string &sql,
                   const std::vector<Value> &bindings = {});

    // Returns true if `sql` returns at least one row.
    bool exists(const std::string &sql,
                const std::vector<Value> &bindings = {});

    // Run `fn` inside a transaction; rolls back automatically on exception.
    void transaction(std::function<void()> fn);

    // Returns the underlying sqlite3 handle (use with care).
    sqlite3 *handle() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace caramel::db
