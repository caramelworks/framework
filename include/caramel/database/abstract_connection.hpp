#pragma once
#include <caramel/database/row.hpp>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::db {

/// Base class for all database errors across all drivers.
class DatabaseError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// Abstract connection interface implemented by all database drivers.
/// Concrete implementations: Connection (SQLite), MySQLConnection, PgConnection.
class AbstractConnection {
  public:
    virtual ~AbstractConnection() = default;

    /// Execute a statement that returns no rows (DDL, INSERT, UPDATE, DELETE).
    virtual void execute(const std::string &sql,
                         const std::vector<Value> &bindings = {}) = 0;

    /// Execute a SELECT and return all matching rows.
    virtual std::vector<Row> select(const std::string &sql,
                                    const std::vector<Value> &bindings = {}) = 0;

    /// Execute a SELECT and return the first row, if any.
    virtual std::optional<Row> select_one(const std::string &sql,
                                          const std::vector<Value> &bindings = {}) = 0;

    /// Execute an INSERT and return the last inserted row id.
    virtual int64_t insert(const std::string &sql,
                           const std::vector<Value> &bindings = {}) = 0;

    /// Returns true if `sql` returns at least one row.
    virtual bool exists(const std::string &sql,
                        const std::vector<Value> &bindings = {}) = 0;

    /// Run `fn` inside a transaction; rolls back automatically on exception.
    virtual void transaction(std::function<void()> fn) = 0;

    /// Driver name: "sqlite", "mysql", "pgsql".
    virtual std::string driver_name() const noexcept = 0;

    /// Positional placeholder for the n-th (1-based) binding.
    /// SQLite/MySQL return "?"; PostgreSQL returns "$1", "$2", etc.
    virtual std::string placeholder(int /*index*/) const noexcept { return "?"; }
};

} // namespace caramel::db
