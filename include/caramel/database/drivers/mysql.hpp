#pragma once
/// MySQL wire protocol client (no libmysqlclient dependency).
/// Implements MySQL Client/Server Protocol v4.1+ using POSIX TCP sockets.
/// Authentication: mysql_native_password (SHA1-based).
/// Supported: COM_QUERY text protocol, result-set parsing, transactions.
#include <caramel/database/abstract_connection.hpp>
#include <caramel/database/row.hpp>
#include <memory>
#include <string>
#include <vector>

namespace caramel::db {

struct MySQLConfig {
    std::string host     = "127.0.0.1";
    uint16_t    port     = 3306;
    std::string username = "root";
    std::string password;
    std::string database;
    int         connect_timeout_ms = 5000;
};

/// MySQL connection using the native wire protocol over a TCP socket.
class MySQLConnection : public AbstractConnection {
  public:
    explicit MySQLConnection(MySQLConfig cfg);
    ~MySQLConnection() override;
    MySQLConnection(const MySQLConnection &) = delete;
    MySQLConnection &operator=(const MySQLConnection &) = delete;
    MySQLConnection(MySQLConnection &&) noexcept;
    MySQLConnection &operator=(MySQLConnection &&) noexcept;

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

    std::string driver_name() const noexcept override { return "mysql"; }

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace caramel::db
