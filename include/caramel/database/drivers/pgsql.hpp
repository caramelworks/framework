#pragma once
/// PostgreSQL wire protocol client (no libpq dependency).
/// Implements PostgreSQL Frontend/Backend Protocol v3.0 using POSIX TCP sockets.
/// Authentication: MD5 password (default) and trust.
/// Supported: simple query protocol, result-set parsing, transactions.
#include <caramel/database/abstract_connection.hpp>
#include <caramel/database/row.hpp>
#include <memory>
#include <string>
#include <vector>

namespace caramel::db {

struct PgConfig {
    std::string host     = "127.0.0.1";
    uint16_t    port     = 5432;
    std::string username = "postgres";
    std::string password;
    std::string database;
    int         connect_timeout_ms = 5000;
};

/// PostgreSQL connection using the native wire protocol over a TCP socket.
class PgConnection : public AbstractConnection {
  public:
    explicit PgConnection(PgConfig cfg);
    ~PgConnection() override;
    PgConnection(const PgConnection &) = delete;
    PgConnection &operator=(const PgConnection &) = delete;
    PgConnection(PgConnection &&) noexcept;
    PgConnection &operator=(PgConnection &&) noexcept;

    void execute(const std::string &sql,
                 const std::vector<Value> &bindings = {}) override;

    std::vector<Row> select(const std::string &sql,
                             const std::vector<Value> &bindings = {}) override;

    std::optional<Row> select_one(const std::string &sql,
                                   const std::vector<Value> &bindings = {}) override;

    int64_t insert(const std::string &sql,
                   const std::vector<Value> &bindings = {}) override;

    bool exists(const std::string &sql,
                const std::vector<Value> &bindings = {}) override;

    void transaction(std::function<void()> fn) override;

    std::string driver_name() const noexcept override { return "pgsql"; }

    /// PostgreSQL uses $1, $2, … positional placeholders.
    std::string placeholder(int index) const noexcept override {
        return "$" + std::to_string(index);
    }

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace caramel::db
