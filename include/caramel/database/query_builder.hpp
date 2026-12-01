#pragma once
#include <caramel/database/abstract_connection.hpp>
#include <caramel/database/connection.hpp>
#include <caramel/database/row.hpp>
#include <optional>
#include <string>
#include <vector>

namespace caramel::db {

// A fluent SQL query builder backed by any AbstractConnection.
// Adapts placeholder syntax to the driver (? for SQLite/MySQL, $N for PostgreSQL).
class QueryBuilder {
  public:
    explicit QueryBuilder(AbstractConnection &conn, std::string table)
        : conn_(conn), table_(std::move(table)) {}

    // --- SELECT ---
    QueryBuilder &select(std::vector<std::string> columns) {
        columns_ = std::move(columns);
        return *this;
    }
    QueryBuilder &where(std::string condition, std::vector<Value> bindings = {}) {
        wheres_.push_back(std::move(condition));
        for (auto &b : bindings)
            bindings_.push_back(std::move(b));
        return *this;
    }
    QueryBuilder &where(const std::string &column, const Value &value) {
        wheres_.push_back(column + " = ?");
        bindings_.push_back(value);
        return *this;
    }
    QueryBuilder &order_by(std::string column, bool asc = true) {
        orders_.push_back(std::move(column) + (asc ? " ASC" : " DESC"));
        return *this;
    }
    QueryBuilder &limit(int64_t n) {
        limit_ = n;
        return *this;
    }
    QueryBuilder &offset(int64_t n) {
        offset_ = n;
        return *this;
    }

    // Execute SELECT and return all rows.
    std::vector<Row> get() { return conn_.select(build_select(), bindings_); }

    // Execute SELECT and return first row.
    std::optional<Row> first() { return conn_.select_one(build_select(true), bindings_); }

    // Return true if at least one row matches.
    bool exists() {
        return conn_.exists("SELECT 1 FROM " + table_ + build_where_clause(), bindings_);
    }

    // COUNT(*).
    int64_t count() {
        auto row = conn_.select_one("SELECT COUNT(*) AS n FROM " + table_ + build_where_clause(),
                                    bindings_);
        return row ? row->integer("n") : 0;
    }

    // --- INSERT ---
    // Insert a row from column→value pairs; returns last inserted rowid.
    int64_t insert(const std::vector<std::pair<std::string, Value>> &data) {
        std::string cols, placeholders;
        std::vector<Value> vals;
        for (std::size_t i = 0; i < data.size(); ++i) {
            if (i) { cols += ", "; placeholders += ", "; }
            cols += data[i].first;
            placeholders += "?";
            vals.push_back(data[i].second);
        }
        return conn_.insert("INSERT INTO " + table_ + " (" + cols + ") VALUES (" +
                            placeholders + ")", vals);
    }

    // --- UPDATE ---
    // Update columns matching current where clauses; returns nothing.
    void update(const std::vector<std::pair<std::string, Value>> &data) {
        std::string set_clause;
        std::vector<Value> vals;
        for (std::size_t i = 0; i < data.size(); ++i) {
            if (i) set_clause += ", ";
            set_clause += data[i].first + " = ?";
            vals.push_back(data[i].second);
        }
        for (auto &b : bindings_) vals.push_back(b);
        conn_.execute("UPDATE " + table_ + " SET " + set_clause + build_where_clause(), vals);
    }

    // --- DELETE ---
    void delete_() {
        conn_.execute("DELETE FROM " + table_ + build_where_clause(), bindings_);
    }

  private:
    std::string build_where_clause() const {
        if (wheres_.empty()) return "";
        std::string clause = " WHERE ";
        for (std::size_t i = 0; i < wheres_.size(); ++i) {
            if (i) clause += " AND ";
            clause += "(" + wheres_[i] + ")";
        }
        return clause;
    }
    std::string build_select(bool force_limit_one = false) const {
        std::string sql = "SELECT ";
        if (columns_.empty()) {
            sql += "*";
        } else {
            for (std::size_t i = 0; i < columns_.size(); ++i) {
                if (i) sql += ", ";
                sql += columns_[i];
            }
        }
        sql += " FROM " + table_;
        sql += build_where_clause();
        if (!orders_.empty()) {
            sql += " ORDER BY ";
            for (std::size_t i = 0; i < orders_.size(); ++i) {
                if (i) sql += ", ";
                sql += orders_[i];
            }
        }
        if (force_limit_one) {
            sql += " LIMIT 1";
        } else {
            if (limit_.has_value())
                sql += " LIMIT " + std::to_string(*limit_);
            if (offset_.has_value())
                sql += " OFFSET " + std::to_string(*offset_);
        }
        return sql;
    }

    AbstractConnection &conn_;
    std::string table_;
    std::vector<std::string> columns_;
    std::vector<std::string> wheres_;
    std::vector<Value> bindings_;
    std::vector<std::string> orders_;
    std::optional<int64_t> limit_;
    std::optional<int64_t> offset_;
};

// Factory: create a QueryBuilder for the given table on any connection.
inline QueryBuilder table(AbstractConnection &conn, const std::string &table_name) {
    return QueryBuilder(conn, table_name);
}
// Overload for the concrete SQLite Connection (backward compatibility).
inline QueryBuilder table(Connection &conn, const std::string &table_name) {
    return QueryBuilder(static_cast<AbstractConnection &>(conn), table_name);
}

} // namespace caramel::db
