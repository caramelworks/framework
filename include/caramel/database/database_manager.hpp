#pragma once
/// DatabaseManager: config-driven connection factory.
/// Mirrors Laravel's DB::connection() and config/database.php conventions.
#include <caramel/database/abstract_connection.hpp>
#include <caramel/database/connection.hpp>
#include <caramel/database/drivers/mysql.hpp>
#include <caramel/database/drivers/pgsql.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>

namespace caramel::db {

/// Connection configuration for any supported driver.
struct ConnectionConfig {
    std::string driver;    ///< "sqlite" | "mysql" | "pgsql"

    // SQLite
    std::string database;  ///< path for SQLite; db name for MySQL/PgSQL

    // MySQL / PostgreSQL
    std::string host     = "127.0.0.1";
    uint16_t    port     = 0;         ///< 0 → driver default (3306/5432)
    std::string username;
    std::string password;
};

/// Creates and owns named database connections.
/// Usage mirrors Laravel's DB facade / config/database.php:
///
///   DatabaseManager mgr;
///   mgr.add_connection("default", {.driver="sqlite", .database=":memory:"});
///   auto &conn = mgr.connection();          // default
///   auto &pg   = mgr.connection("reports"); // named
class DatabaseManager {
  public:
    /// Register a named connection configuration.
    void add_connection(const std::string &name, ConnectionConfig cfg) {
        configs_[name] = std::move(cfg);
        // Invalidate cached connection if any
        connections_.erase(name);
    }

    /// Set the default connection name (defaults to "default").
    void set_default(const std::string &name) { default_ = name; }

    /// Return the default connection (lazy-constructed).
    AbstractConnection &connection() { return connection(default_); }

    /// Return a named connection (lazy-constructed and cached).
    AbstractConnection &connection(const std::string &name) {
        auto it = connections_.find(name);
        if (it != connections_.end()) return *it->second;

        auto cfg_it = configs_.find(name);
        if (cfg_it == configs_.end())
            throw DatabaseError("DatabaseManager: no connection configured for '" + name + "'");

        auto conn = make_connection(cfg_it->second);
        auto &ref = *conn;
        connections_[name] = std::move(conn);
        return ref;
    }

    /// Disconnect a named connection (next call to connection() will reconnect).
    void disconnect(const std::string &name) { connections_.erase(name); }
    void disconnect()                          { disconnect(default_); }

  private:
    std::string                                             default_ = "default";
    std::unordered_map<std::string, ConnectionConfig>       configs_;
    std::unordered_map<std::string, std::unique_ptr<AbstractConnection>> connections_;

    static std::unique_ptr<AbstractConnection> make_connection(const ConnectionConfig &cfg) {
        if (cfg.driver == "sqlite") {
            return std::make_unique<Connection>(cfg.database);
        }
        if (cfg.driver == "mysql") {
            MySQLConfig mc;
            mc.host     = cfg.host;
            mc.port     = cfg.port != 0 ? cfg.port : 3306;
            mc.username = cfg.username;
            mc.password = cfg.password;
            mc.database = cfg.database;
            return std::make_unique<MySQLConnection>(std::move(mc));
        }
        if (cfg.driver == "pgsql") {
            PgConfig pc;
            pc.host     = cfg.host;
            pc.port     = cfg.port != 0 ? cfg.port : 5432;
            pc.username = cfg.username;
            pc.password = cfg.password;
            pc.database = cfg.database;
            return std::make_unique<PgConnection>(std::move(pc));
        }
        throw DatabaseError("DatabaseManager: unknown driver '" + cfg.driver + "'");
    }
};

} // namespace caramel::db
