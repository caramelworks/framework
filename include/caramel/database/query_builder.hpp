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

    // WHERE column LIKE pattern
    QueryBuilder &where_like(const std::string &column, const std::string &pattern, bool case_sensitive = true) {
        where_clauses_.push_back({column + (case_sensitive ? " LIKE ?" : " LIKE ? COLLATE NOCASE"), false});
        bindings_.push_back(pattern);
        return *this;
    }
    QueryBuilder &where_not_like(const std::string &column, const std::string &pattern) {
        where_clauses_.push_back({column + " NOT LIKE ?", false});
        bindings_.push_back(pattern);
        return *this;
    }

    // WHERE column1 op column2
    QueryBuilder &where_column(const std::string &col1, const std::string &op, const std::string &col2) {
        where_clauses_.push_back({col1 + " " + op + " " + col2, false});
        return *this;
    }
    QueryBuilder &where_column(const std::string &col1, const std::string &col2) {
        return where_column(col1, "=", col2);
    }

    // WHERE date(column) = value, etc.
    QueryBuilder &where_date(const std::string &column, const std::string &op, const std::string &value) {
        where_clauses_.push_back({"date(" + column + ") " + op + " ?", false});
        bindings_.push_back(value);
        return *this;
    }
    QueryBuilder &where_month(const std::string &column, const std::string &op, const std::string &value) {
        where_clauses_.push_back({"strftime('%m', " + column + ") " + op + " ?", false});
        bindings_.push_back(value);
        return *this;
    }
    QueryBuilder &where_day(const std::string &column, const std::string &op, const std::string &value) {
        where_clauses_.push_back({"strftime('%d', " + column + ") " + op + " ?", false});
        bindings_.push_back(value);
        return *this;
    }
    QueryBuilder &where_year(const std::string &column, const std::string &op, const std::string &value) {
        where_clauses_.push_back({"strftime('%Y', " + column + ") " + op + " ?", false});
        bindings_.push_back(value);
        return *this;
    }
    QueryBuilder &where_time(const std::string &column, const std::string &op, const std::string &value) {
        where_clauses_.push_back({"time(" + column + ") " + op + " ?", false});
        bindings_.push_back(value);
        return *this;
    }

    // --- DISTINCT ---
    QueryBuilder &distinct() {
        distinct_ = true;
        return *this;
    }

    // --- RAW SELECT ---
    QueryBuilder &select_raw(const std::string &expression, std::vector<Value> bindings = {}) {
        raw_columns_.push_back(expression);
        for (auto &b : bindings)
            select_bindings_.push_back(std::move(b));
        return *this;
    }

    // --- ORDER shortcuts ---
    QueryBuilder &order_by_desc(const std::string &column) {
        return order_by(column, false);
    }
    QueryBuilder &latest(const std::string &column = "created_at") {
        return order_by(column, false);
    }
    QueryBuilder &oldest(const std::string &column = "created_at") {
        return order_by(column, true);
    }
    QueryBuilder &in_random_order() {
        orders_.push_back("RANDOM()");
        return *this;
    }
    QueryBuilder &reorder() {
        orders_.clear();
        return *this;
    }

    // --- Conditional ---
    template <typename Fn>
    QueryBuilder &when(bool condition, Fn &&fn) {
        if (condition) fn(*this);
        return *this;
    }
    template <typename Fn>
    QueryBuilder &unless(bool condition, Fn &&fn) {
        if (!condition) fn(*this);
        return *this;
    }
    template <typename Fn, typename Else>
    QueryBuilder &when(bool condition, Fn &&fn, Else &&else_fn) {
        if (condition) fn(*this);
        else else_fn(*this);
        return *this;
    }

    // --- tap ---
    template <typename Fn>
    QueryBuilder &tap(Fn &&fn) {
        fn(*this);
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
    std::vector<Row> get() {
        auto all_bindings = merged_bindings();
        return conn_.select(build_select(), all_bindings);
    }

    // Execute SELECT and return first row.
    std::optional<Row> first() {
        auto all_bindings = merged_bindings();
        return conn_.select_one(build_select(true), all_bindings);
    }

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

    // Process results in ordered chunks by ID. Callback returns false to stop.
    void chunk_by_id(int64_t size, std::function<bool(std::vector<Row>)> callback,
                     const std::string &column = "id") {
        int64_t last_id = 0;
        while (true) {
            auto saved_where = where_clauses_;
            auto saved_bindings = bindings_;
            auto saved_limit = limit_;
            auto saved_offset = offset_;
            auto saved_orders = orders_;
            where(column + " > ?", std::vector<Value>{Value{last_id}});
            order_by(column, true);
            limit_ = size;
            offset_ = std::nullopt;
            auto rows = get();
            where_clauses_ = saved_where;
            bindings_ = saved_bindings;
            limit_ = saved_limit;
            offset_ = saved_offset;
            orders_ = saved_orders;
            if (rows.empty()) break;
            last_id = rows.back().integer(column);
            if (!callback(std::move(rows))) break;
        }
    }

    // Return exactly one row; throw if 0 or more than 1 results.
    Row sole() {
        auto saved_limit = limit_;
        limit_ = 2;
        auto rows = get();
        limit_ = saved_limit;
        if (rows.empty())
            throw std::runtime_error("No records found");
        if (rows.size() > 1)
            throw std::runtime_error("Multiple records found when exactly one expected");
        return std::move(rows[0]);
    }

    // Return first row, or call callback if none found.
    template <typename Fn>
    Row first_or(Fn &&fn) {
        auto row = first();
        if (row) return std::move(*row);
        return fn();
    }

    // Find by primary key, or call callback if not found.
    template <typename Fn>
    Row find_or(int64_t id, Fn &&fn, const std::string &pk = "id") {
        auto row = find(id, pk);
        if (row) return std::move(*row);
        return fn();
    }

    // Get the SQL string (for debugging).
    std::string to_sql() const { return build_select(); }
    std::string to_raw_sql() const {
        auto sql = build_select();
        // Simple replacement for debugging only
        for (const auto &b : bindings_) {
            auto pos = sql.find('?');
            if (pos == std::string::npos) break;
            std::string replacement;
            if (auto *s = std::get_if<std::string>(&b))
                replacement = "'" + *s + "'";
            else if (auto *i = std::get_if<int64_t>(&b))
                replacement = std::to_string(*i);
            else if (auto *d = std::get_if<double>(&b))
                replacement = std::to_string(*d);
            else if (std::holds_alternative<std::nullptr_t>(b))
                replacement = "NULL";
            else
                replacement = "?";
            sql.replace(pos, 1, replacement);
        }
        return sql;
    }

    // Increment/decrement a column's value.
    void increment(const std::string &column, int64_t amount = 1,
                   const std::vector<std::pair<std::string, Value>> &extra = {}) {
        std::string set_clause = column + " = " + column + " + ?";
        std::vector<Value> vals{amount};
        for (const auto &[k, v] : extra) {
            set_clause += ", " + k + " = ?";
            vals.push_back(v);
        }
        for (auto &b : bindings_) vals.push_back(b);
        conn_.execute("UPDATE " + table_ + " SET " + set_clause + build_where_clause(), vals);
    }
    void decrement(const std::string &column, int64_t amount = 1,
                   const std::vector<std::pair<std::string, Value>> &extra = {}) {
        increment(column, -amount, extra);
    }

    // --- INSERT OR IGNORE ---
    int64_t insert_or_ignore(const std::vector<std::pair<std::string, Value>> &data) {
        std::string cols, placeholders;
        std::vector<Value> vals;
        for (std::size_t i = 0; i < data.size(); ++i) {
            if (i) { cols += ", "; placeholders += ", "; }
            cols += data[i].first;
            placeholders += "?";
            vals.push_back(data[i].second);
        }
        return conn_.insert("INSERT OR IGNORE INTO " + table_ + " (" + cols + ") VALUES (" +
                            placeholders + ")", vals);
    }

    // --- UPSERT (INSERT ... ON CONFLICT ... DO UPDATE) ---
    int64_t upsert(const std::vector<std::pair<std::string, Value>> &data,
                   const std::vector<std::string> &unique_columns,
                   const std::vector<std::string> &update_columns) {
        std::string cols, placeholders;
        std::vector<Value> vals;
        for (std::size_t i = 0; i < data.size(); ++i) {
            if (i) { cols += ", "; placeholders += ", "; }
            cols += data[i].first;
            placeholders += "?";
            vals.push_back(data[i].second);
        }
        std::string conflict_cols;
        for (std::size_t i = 0; i < unique_columns.size(); ++i) {
            if (i) conflict_cols += ", ";
            conflict_cols += unique_columns[i];
        }
        std::string update_set;
        for (std::size_t i = 0; i < update_columns.size(); ++i) {
            if (i) update_set += ", ";
            update_set += update_columns[i] + " = excluded." + update_columns[i];
        }
        return conn_.insert("INSERT INTO " + table_ + " (" + cols + ") VALUES (" + placeholders +
                            ") ON CONFLICT (" + conflict_cols + ") DO UPDATE SET " + update_set, vals);
    }

    // --- UPDATE OR INSERT ---
    void update_or_insert(const std::vector<std::pair<std::string, Value>> &conditions,
                          const std::vector<std::pair<std::string, Value>> &values) {
        // Check if record exists
        auto qb = QueryBuilder(conn_, table_);
        for (const auto &[k, v] : conditions)
            qb.where(k, v);
        if (qb.exists()) {
            auto qb2 = QueryBuilder(conn_, table_);
            for (const auto &[k, v] : conditions)
                qb2.where(k, v);
            qb2.update(values);
        } else {
            auto all_data = conditions;
            all_data.insert(all_data.end(), values.begin(), values.end());
            auto qb2 = QueryBuilder(conn_, table_);
            qb2.insert(all_data);
        }
    }

    // --- Paginate (simple) ---
    struct PaginatedResult {
        std::vector<Row> data;
        int64_t total;
        int64_t per_page;
        int64_t current_page;
        int64_t last_page;
    };
    PaginatedResult paginate(int64_t per_page = 15, int64_t page = 1) {
        auto total = count();
        auto last_page = (total + per_page - 1) / per_page;
        if (last_page < 1) last_page = 1;
        if (page < 1) page = 1;
        limit_ = per_page;
        offset_ = (page - 1) * per_page;
        auto data = get();
        limit_ = std::nullopt;
        offset_ = std::nullopt;
        return {std::move(data), total, per_page, page, last_page};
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

    std::vector<Value> merged_bindings() const {
        if (select_bindings_.empty()) return bindings_;
        auto all = select_bindings_;
        all.insert(all.end(), bindings_.begin(), bindings_.end());
        return all;
    }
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
        if (distinct_) sql += "DISTINCT ";
        if (columns_.empty() && raw_columns_.empty()) {
            sql += "*";
        } else {
            bool first_col = true;
            for (const auto &c : columns_) {
                if (!first_col) sql += ", ";
                sql += c;
                first_col = false;
            }
            for (const auto &rc : raw_columns_) {
                if (!first_col) sql += ", ";
                sql += rc;
                first_col = false;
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
    std::vector<std::string> raw_columns_;
    std::vector<Value> select_bindings_;
    bool distinct_ = false;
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
