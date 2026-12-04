#pragma once
#include <caramel/database/abstract_connection.hpp>
#include <caramel/database/connection.hpp>
#include <caramel/database/row.hpp>
#include <functional>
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

    // --- JOINS ---
    QueryBuilder &join(const std::string &table, const std::string &col1,
                       const std::string &op, const std::string &col2) {
        joins_.push_back("JOIN " + table + " ON " + col1 + " " + op + " " + col2);
        return *this;
    }
    QueryBuilder &left_join(const std::string &table, const std::string &col1,
                            const std::string &op, const std::string &col2) {
        joins_.push_back("LEFT JOIN " + table + " ON " + col1 + " " + op + " " + col2);
        return *this;
    }
    QueryBuilder &right_join(const std::string &table, const std::string &col1,
                             const std::string &op, const std::string &col2) {
        joins_.push_back("RIGHT JOIN " + table + " ON " + col1 + " " + op + " " + col2);
        return *this;
    }
    QueryBuilder &cross_join(const std::string &table) {
        joins_.push_back("CROSS JOIN " + table);
        return *this;
    }

    // AND WHERE condition(s).
    QueryBuilder &where(std::string condition, std::vector<Value> bindings = {}) {
        where_clauses_.push_back({std::move(condition), false});
        for (auto &b : bindings)
            bindings_.push_back(std::move(b));
        return *this;
    }
    QueryBuilder &where(const std::string &column, const Value &value) {
        where_clauses_.push_back({column + " = ?", false});
        bindings_.push_back(value);
        return *this;
    }

    // OR WHERE condition(s).
    QueryBuilder &or_where(std::string condition, std::vector<Value> bindings = {}) {
        where_clauses_.push_back({std::move(condition), true});
        for (auto &b : bindings)
            bindings_.push_back(std::move(b));
        return *this;
    }
    QueryBuilder &or_where(const std::string &column, const Value &value) {
        where_clauses_.push_back({column + " = ?", true});
        bindings_.push_back(value);
        return *this;
    }

    // WHERE column IN (v1, v2, ...)
    // If values is empty, produces WHERE 0=1 (always false).
    QueryBuilder &where_in(const std::string &column, const std::vector<Value> &values) {
        if (values.empty()) {
            where_clauses_.push_back({"0 = 1", false});
            return *this;
        }
        std::string ph;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i) ph += ", ";
            ph += "?";
            bindings_.push_back(values[i]);
        }
        where_clauses_.push_back({column + " IN (" + ph + ")", false});
        return *this;
    }

    // WHERE column NOT IN (v1, v2, ...)
    // If values is empty, no constraint is added (always true).
    QueryBuilder &where_not_in(const std::string &column, const std::vector<Value> &values) {
        if (values.empty()) return *this;
        std::string ph;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i) ph += ", ";
            ph += "?";
            bindings_.push_back(values[i]);
        }
        where_clauses_.push_back({column + " NOT IN (" + ph + ")", false});
        return *this;
    }

    // WHERE column IS NULL
    QueryBuilder &where_null(const std::string &column) {
        where_clauses_.push_back({column + " IS NULL", false});
        return *this;
    }

    // WHERE column IS NOT NULL
    QueryBuilder &where_not_null(const std::string &column) {
        where_clauses_.push_back({column + " IS NOT NULL", false});
        return *this;
    }

    // WHERE column BETWEEN min AND max (inclusive)
    QueryBuilder &where_between(const std::string &column, const Value &min, const Value &max) {
        where_clauses_.push_back({column + " BETWEEN ? AND ?", false});
        bindings_.push_back(min);
        bindings_.push_back(max);
        return *this;
    }

    // WHERE column NOT BETWEEN min AND max
    QueryBuilder &where_not_between(const std::string &column, const Value &min, const Value &max) {
        where_clauses_.push_back({column + " NOT BETWEEN ? AND ?", false});
        bindings_.push_back(min);
        bindings_.push_back(max);
        return *this;
    }

    QueryBuilder &group_by(std::string column) {
        group_by_.push_back(std::move(column));
        return *this;
    }
    QueryBuilder &having(std::string condition, std::vector<Value> bindings = {}) {
        having_ = std::move(condition);
        for (auto &b : bindings)
            bindings_.push_back(std::move(b));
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

    // Return true if no rows match.
    bool doesnt_exist() { return !exists(); }

    // Aggregate functions: SUM, AVG, MIN, MAX on a column.
    double sum(const std::string &column) {
        auto row = conn_.select_one("SELECT SUM(" + column + ") AS n FROM " + table_ + build_where_clause(), bindings_);
        return row ? row->real("n") : 0.0;
    }
    double avg(const std::string &column) {
        auto row = conn_.select_one("SELECT AVG(" + column + ") AS n FROM " + table_ + build_where_clause(), bindings_);
        return row ? row->real("n") : 0.0;
    }
    Value min(const std::string &column) {
        auto row = conn_.select_one("SELECT MIN(" + column + ") AS n FROM " + table_ + build_where_clause(), bindings_);
        return row ? (*row)["n"] : Value{nullptr};
    }
    Value max(const std::string &column) {
        auto row = conn_.select_one("SELECT MAX(" + column + ") AS n FROM " + table_ + build_where_clause(), bindings_);
        return row ? (*row)["n"] : Value{nullptr};
    }

    // Get a single column's value from the first matching row.
    Value value(const std::string &column) {
        auto saved = columns_;
        columns_ = {column};
        auto row = first();
        columns_ = std::move(saved);
        return row ? (*row)[column] : Value{nullptr};
    }

    // Extract a single column from all matching rows as a vector of strings.
    std::vector<std::string> pluck(const std::string &column) {
        auto saved = columns_;
        columns_ = {column};
        auto rows = get();
        columns_ = std::move(saved);
        std::vector<std::string> result;
        result.reserve(rows.size());
        for (const auto &row : rows)
            result.push_back(row.text(column));
        return result;
    }

    // Find a row by primary key (default "id").
    std::optional<Row> find(int64_t id, const std::string &pk = "id") {
        where(pk, id);
        return first();
    }

    // Process results in chunks. Callback returns false to stop.
    void chunk(int64_t size, std::function<bool(std::vector<Row>)> callback) {
        int64_t page_offset = 0;
        while (true) {
            auto saved_limit = limit_;
            auto saved_offset = offset_;
            limit_ = size;
            offset_ = page_offset;
            auto rows = get();
            limit_ = saved_limit;
            offset_ = saved_offset;
            if (rows.empty()) break;
            page_offset += static_cast<int64_t>(rows.size());
            if (!callback(std::move(rows))) break;
        }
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
    struct WhereClause {
        std::string condition;
        bool is_or;  // false = AND, true = OR
    };

    std::string build_where_clause() const {
        if (where_clauses_.empty()) return "";
        std::string clause = " WHERE ";
        for (std::size_t i = 0; i < where_clauses_.size(); ++i) {
            if (i > 0)
                clause += where_clauses_[i].is_or ? " OR " : " AND ";
            clause += "(" + where_clauses_[i].condition + ")";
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
        for (const auto &j : joins_)
            sql += " " + j;
        sql += build_where_clause();
        if (!group_by_.empty()) {
            sql += " GROUP BY ";
            for (std::size_t i = 0; i < group_by_.size(); ++i) {
                if (i) sql += ", ";
                sql += group_by_[i];
            }
            if (!having_.empty())
                sql += " HAVING " + having_;
        }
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
    std::vector<std::string> joins_;
    std::vector<WhereClause> where_clauses_;
    std::vector<Value> bindings_;
    std::vector<std::string> group_by_;
    std::string having_;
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
