#include <caramel/database/connection.hpp>
#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace caramel::db {

struct Connection::Impl {
    sqlite3 *db = nullptr;
    explicit Impl(const std::string &path) {
        const int rc = sqlite3_open(path.c_str(), &db);
        if (rc != SQLITE_OK) {
            const std::string msg = sqlite3_errmsg(db);
            sqlite3_close(db);
            db = nullptr;
            throw DatabaseError("Cannot open database '" + path + "': " + msg);
        }
        sqlite3_busy_timeout(db, 5000);
    }
    ~Impl() {
        if (db)
            sqlite3_close(db);
    }
};

Connection::Connection(const std::string &path) : impl_(std::make_unique<Impl>(path)) {}
Connection::~Connection() = default;
Connection::Connection(Connection &&) noexcept = default;
Connection &Connection::operator=(Connection &&) noexcept = default;
sqlite3 *Connection::handle() const noexcept { return impl_->db; }

// Bind a Value to a prepared statement at 1-based position.
static void bind_value(sqlite3_stmt *stmt, int pos, const Value &val) {
    int rc = SQLITE_OK;
    if (std::holds_alternative<std::nullptr_t>(val)) {
        rc = sqlite3_bind_null(stmt, pos);
    } else if (auto *p = std::get_if<int64_t>(&val)) {
        rc = sqlite3_bind_int64(stmt, pos, *p);
    } else if (auto *p = std::get_if<double>(&val)) {
        rc = sqlite3_bind_double(stmt, pos, *p);
    } else if (auto *p = std::get_if<std::string>(&val)) {
        rc = sqlite3_bind_text(stmt, pos, p->c_str(), static_cast<int>(p->size()), SQLITE_TRANSIENT);
    } else if (auto *p = std::get_if<std::vector<uint8_t>>(&val)) {
        rc = sqlite3_bind_blob(stmt, pos, p->data(), static_cast<int>(p->size()), SQLITE_TRANSIENT);
    }
    if (rc != SQLITE_OK)
        throw DatabaseError(std::string("Bind error: ") + sqlite3_errmsg(sqlite3_db_handle(stmt)));
}

// Extract a Value from a column in a prepared statement result row.
static Value column_value(sqlite3_stmt *stmt, int col) {
    switch (sqlite3_column_type(stmt, col)) {
    case SQLITE_NULL:    return nullptr;
    case SQLITE_INTEGER: return static_cast<int64_t>(sqlite3_column_int64(stmt, col));
    case SQLITE_FLOAT:   return sqlite3_column_double(stmt, col);
    case SQLITE_TEXT: {
        const char *text = reinterpret_cast<const char *>(sqlite3_column_text(stmt, col));
        return std::string(text ? text : "");
    }
    case SQLITE_BLOB: {
        const auto *data = static_cast<const uint8_t *>(sqlite3_column_blob(stmt, col));
        const int bytes = sqlite3_column_bytes(stmt, col);
        return std::vector<uint8_t>(data, data + bytes);
    }
    default: return nullptr;
    }
}

// Prepare a statement, bind values, return the stmt. Caller must finalize.
static sqlite3_stmt *prepare_and_bind(sqlite3 *db, const std::string &sql,
                                       const std::vector<Value> &bindings) {
    sqlite3_stmt *stmt = nullptr;
    const int rc = sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr);
    if (rc != SQLITE_OK)
        throw DatabaseError(std::string("SQL error: ") + sqlite3_errmsg(db) + " in: " + sql);
    for (int i = 0; i < static_cast<int>(bindings.size()); ++i)
        bind_value(stmt, i + 1, bindings[i]);
    return stmt;
}

void Connection::execute(const std::string &sql, const std::vector<Value> &bindings) {
    sqlite3_stmt *stmt = prepare_and_bind(impl_->db, sql, bindings);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW)
        throw DatabaseError(std::string("Execute error: ") + sqlite3_errmsg(impl_->db));
}

std::vector<Row> Connection::select(const std::string &sql, const std::vector<Value> &bindings) {
    sqlite3_stmt *stmt = prepare_and_bind(impl_->db, sql, bindings);
    std::vector<Row> rows;
    const int ncols = sqlite3_column_count(stmt);
    std::vector<std::string> col_names;
    for (int i = 0; i < ncols; ++i)
        col_names.emplace_back(sqlite3_column_name(stmt, i));
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        std::vector<Value> vals;
        vals.reserve(static_cast<std::size_t>(ncols));
        for (int i = 0; i < ncols; ++i)
            vals.push_back(column_value(stmt, i));
        rows.emplace_back(col_names, std::move(vals));
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE)
        throw DatabaseError(std::string("Select error: ") + sqlite3_errmsg(impl_->db));
    return rows;
}

std::optional<Row> Connection::select_one(const std::string &sql,
                                           const std::vector<Value> &bindings) {
    auto rows = select(sql, bindings);
    if (rows.empty())
        return std::nullopt;
    return std::move(rows[0]);
}

int64_t Connection::insert(const std::string &sql, const std::vector<Value> &bindings) {
    execute(sql, bindings);
    return static_cast<int64_t>(sqlite3_last_insert_rowid(impl_->db));
}

bool Connection::exists(const std::string &sql, const std::vector<Value> &bindings) {
    auto row = select_one(sql, bindings);
    return row.has_value();
}

void Connection::transaction(std::function<void()> fn) {
    execute("BEGIN");
    try {
        fn();
        execute("COMMIT");
    } catch (...) {
        try { execute("ROLLBACK"); } catch (...) {}
        throw;
    }
}

} // namespace caramel::db
