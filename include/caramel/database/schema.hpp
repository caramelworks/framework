#pragma once
#include <caramel/database/connection.hpp>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::db {

// ---------------------------------------------------------------------------
// Blueprint: fluent column/index definitions used inside create_table / table
// ---------------------------------------------------------------------------
class Blueprint {
  public:
    struct ColumnDef {
        std::string name;
        std::string type;        // SQL type fragment
        bool primary  = false;
        bool nullable = true;
        bool unique_col = false;
        bool autoincrement = false;
        std::optional<std::string> default_val;
        std::string extra;       // any raw SQL appended after type
    };
    struct IndexDef {
        std::string name;
        std::vector<std::string> columns;
        bool unique_idx = false;
    };

    // --- Integer columns ---
    Blueprint &id(const std::string &col = "id") {
        auto &c = add(col, "INTEGER");
        c.primary = c.autoincrement = true;
        c.nullable = false;
        return *this;
    }
    Blueprint &integer(const std::string &col)  { add(col, "INTEGER"); return *this; }
    Blueprint &big_integer(const std::string &col) { add(col, "INTEGER"); return *this; }
    Blueprint &tiny_integer(const std::string &col) { add(col, "INTEGER"); return *this; }
    Blueprint &boolean(const std::string &col)  { add(col, "INTEGER"); return *this; }

    // --- Real columns ---
    Blueprint &real(const std::string &col)   { add(col, "REAL"); return *this; }
    Blueprint &double_(const std::string &col) { add(col, "REAL"); return *this; }
    Blueprint &float_(const std::string &col)  { add(col, "REAL"); return *this; }

    // --- Text columns ---
    Blueprint &text(const std::string &col)         { add(col, "TEXT"); return *this; }
    Blueprint &string(const std::string &col, int = 255) { add(col, "TEXT"); return *this; }
    Blueprint &long_text(const std::string &col)    { add(col, "TEXT"); return *this; }
    Blueprint &json(const std::string &col)         { add(col, "TEXT"); return *this; }

    // --- Blob columns ---
    Blueprint &blob(const std::string &col) { add(col, "BLOB"); return *this; }

    // --- Timestamps convenience ---
    Blueprint &timestamps() {
        add("created_at", "TEXT").nullable = true;
        add("updated_at", "TEXT").nullable = true;
        return *this;
    }
    Blueprint &timestamp(const std::string &col) { add(col, "TEXT"); return *this; }

    // --- Soft deletes ---
    Blueprint &soft_deletes() {
        add("deleted_at", "TEXT").nullable = true;
        return *this;
    }

    // --- Foreign key (simple reference stored as INTEGER) ---
    Blueprint &foreign_id(const std::string &col) {
        add(col, "INTEGER");
        return *this;
    }

    // --- Modifiers (applied to the last-defined column) ---
    Blueprint &nullable(bool val = true) {
        last().nullable = val;
        return *this;
    }
    Blueprint &not_null() { return nullable(false); }
    Blueprint &unique() { last().unique_col = true; return *this; }
    Blueprint &default_value(const std::string &val) {
        last().default_val = val;
        return *this;
    }
    Blueprint &default_value(int64_t val) {
        last().default_val = std::to_string(val);
        return *this;
    }

    // --- Explicit indexes ---
    Blueprint &index(std::vector<std::string> cols, const std::string &name = "") {
        IndexDef d;
        d.columns = std::move(cols);
        d.name = name;
        d.unique_idx = false;
        indexes_.push_back(std::move(d));
        return *this;
    }
    Blueprint &unique_index(std::vector<std::string> cols, const std::string &name = "") {
        IndexDef d;
        d.columns = std::move(cols);
        d.name = name;
        d.unique_idx = true;
        indexes_.push_back(std::move(d));
        return *this;
    }

    // Accessors used by Schema to build SQL
    const std::vector<ColumnDef> &columns() const { return columns_; }
    const std::vector<IndexDef>  &indexes() const  { return indexes_; }

  private:
    ColumnDef &add(const std::string &name, const std::string &type) {
        columns_.push_back({name, type});
        return columns_.back();
    }
    ColumnDef &last() {
        if (columns_.empty())
            throw std::logic_error("Blueprint: no column defined yet");
        return columns_.back();
    }
    std::vector<ColumnDef> columns_;
    std::vector<IndexDef>  indexes_;
};

// ---------------------------------------------------------------------------
// Schema: static helpers that compile Blueprint -> SQL and run it
// ---------------------------------------------------------------------------
class Schema {
  public:
    // Create a new table.
    static void create(Connection &conn, const std::string &table,
                       std::function<void(Blueprint &)> callback) {
        Blueprint bp;
        callback(bp);
        std::string sql = "CREATE TABLE " + table + " (\n";
        bool first = true;
        const auto &cols = bp.columns();
        // Find the primary key column if any
        for (const auto &c : cols) {
            if (!first) sql += ",\n";
            first = false;
            sql += "    " + c.name + " " + c.type;
            if (c.primary) {
                sql += " PRIMARY KEY";
                if (c.autoincrement) sql += " AUTOINCREMENT";
            }
            if (!c.nullable && !c.primary) sql += " NOT NULL";
            if (c.unique_col) sql += " UNIQUE";
            if (c.default_val) sql += " DEFAULT " + *c.default_val;
        }
        sql += "\n)";
        conn.execute(sql);
        create_indexes(conn, table, bp.indexes());
    }

    // Drop a table if it exists.
    static void drop_if_exists(Connection &conn, const std::string &table) {
        conn.execute("DROP TABLE IF EXISTS " + table);
    }

    // Drop a table (errors if absent).
    static void drop(Connection &conn, const std::string &table) {
        conn.execute("DROP TABLE " + table);
    }

    // Returns true if the table exists.
    static bool has_table(Connection &conn, const std::string &table) {
        return conn.exists(
            "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?",
            {table});
    }

    // Returns true if column exists in table.
    static bool has_column(Connection &conn, const std::string &table,
                            const std::string &column) {
        auto rows = conn.select("PRAGMA table_info(" + table + ")");
        for (const auto &r : rows)
            if (r.text("name") == column) return true;
        return false;
    }

    // Add a column to an existing table (SQLite ALTER TABLE ADD COLUMN).
    static void add_column(Connection &conn, const std::string &table,
                            std::function<void(Blueprint &)> callback) {
        Blueprint bp;
        callback(bp);
        for (const auto &c : bp.columns()) {
            std::string sql = "ALTER TABLE " + table + " ADD COLUMN " +
                              c.name + " " + c.type;
            if (!c.nullable) sql += " NOT NULL";
            if (c.default_val) sql += " DEFAULT " + *c.default_val;
            conn.execute(sql);
        }
    }

    // Rename a table.
    static void rename(Connection &conn, const std::string &from,
                        const std::string &to) {
        conn.execute("ALTER TABLE " + from + " RENAME TO " + to);
    }

  private:
    static void create_indexes(Connection &conn, const std::string &table,
                                const std::vector<Blueprint::IndexDef> &idxs) {
        int auto_n = 0;
        for (const auto &idx : idxs) {
            std::string name = idx.name.empty()
                ? table + "_idx_" + std::to_string(++auto_n)
                : idx.name;
            std::string cols;
            for (std::size_t i = 0; i < idx.columns.size(); ++i) {
                if (i) cols += ", ";
                cols += idx.columns[i];
            }
            std::string sql = std::string(idx.unique_idx ? "CREATE UNIQUE INDEX " : "CREATE INDEX ");
            sql += name + " ON " + table + " (" + cols + ")";
            conn.execute(sql);
        }
    }
};

} // namespace caramel::db
