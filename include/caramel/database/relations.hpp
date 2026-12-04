#pragma once
// caramel/database/relations.hpp — Eloquent-style model relationships
//
// Provides four relationship types that any Model<Derived> can use:
//
//   has_one<Related>(conn, foreign_key)         — Derived has one Related
//   has_many<Related>(conn, foreign_key)        — Derived has many Related
//   belongs_to<Owner>(conn, foreign_key)        — Derived belongs to Owner
//   belongs_to_many<Related>(conn, pivot, lk, fk) — many-to-many via pivot
//
// Relationship results are plain vectors or optional<Related> values.
// Eager loading helpers:
//   load_has_many<Related>(conn, models, fk)    — batch-load N+1-free
//   load_belongs_to<Owner>(conn, models, fk)    — batch-load N+1-free
//
// All helpers live as free functions in caramel::db::relations to keep
// the Model<Derived> base class lean (no intrusive changes needed).

#include <caramel/database/model.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace caramel::db::relations {

// ---------------------------------------------------------------------------
// has_one<Related>
// Returns the first Related where Related::table().foreign_key == owner.id()
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::optional<Related> has_one(Connection &conn,
                                const Owner &owner,
                                const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (owner.table_name() + "_id")
        : foreign_key;
    return Related::query(conn)
                   .where(fk, Value{owner.id()})
                   .first();
}

// ---------------------------------------------------------------------------
// has_many<Related>
// Returns all Related where Related::table().foreign_key == owner.id()
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::vector<Related> has_many(Connection &conn,
                               const Owner &owner,
                               const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (owner.table_name() + "_id")
        : foreign_key;
    return Related::query(conn)
                   .where(fk, Value{owner.id()})
                   .get();
}

// ---------------------------------------------------------------------------
// belongs_to<Owner>
// Returns the Owner whose pk matches owned.foreign_key column value
// ---------------------------------------------------------------------------
template<typename Owner, typename Owned>
std::optional<Owner> belongs_to(Connection &conn,
                                 const Owned &owned,
                                 const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (Owner::table() + "_id")
        : foreign_key;
    int64_t owner_id = owned.integer(fk);
    return Owner::find(conn, owner_id);
}

// ---------------------------------------------------------------------------
// belongs_to_many<Related>
// Many-to-many via a pivot table.
//   pivot       — pivot table name (e.g. "post_tag")
//   local_key   — column in pivot pointing to Owner (e.g. "post_id")
//   foreign_key — column in pivot pointing to Related (e.g. "tag_id")
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::vector<Related> belongs_to_many(Connection &conn,
                                      const Owner &owner,
                                      const std::string &pivot,
                                      const std::string &local_key,
                                      const std::string &foreign_key) {
    // SELECT related_pk FROM pivot WHERE local_key = owner.id()
    std::string pk = Related::table() + ".id";
    std::string sql = "SELECT " + foreign_key +
                      " FROM "  + pivot +
                      " WHERE " + local_key + " = ?";
    auto rows = conn.select(sql, {Value{owner.id()}});

    std::vector<Related> result;
    for (const auto &row : rows) {
        int64_t related_id = as_int(row[foreign_key]);
        auto rel = Related::find(conn, related_id);
        if (rel) result.push_back(std::move(*rel));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Eager loaders — batch load to prevent N+1
// ---------------------------------------------------------------------------

// Eager load has_many: for a list of Owner models, fetch all Related in one
// query and distribute by foreign key.
// Returns map from owner.id() → vector<Related>
template<typename Related, typename Owner>
std::unordered_map<int64_t, std::vector<Related>>
eager_load_has_many(Connection &conn,
                    const std::vector<Owner> &owners,
                    const std::string &foreign_key = "") {
    if (owners.empty()) return {};
    std::string fk = foreign_key.empty()
        ? (owners.front().table_name() + "_id")
        : foreign_key;

    // Build "WHERE fk IN (id1, id2, ...)"
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &o : owners) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{o.id()});
    }
    auto rows_raw = conn.select(
        "SELECT * FROM " + Related::table() + " WHERE " + fk + " IN (" + in_clause + ")",
        ids);

    std::unordered_map<int64_t, std::vector<Related>> result;
    for (auto &row : rows_raw) {
        Related r;
        r.load_from_row(row);
        int64_t owner_id = as_int(row[fk]);
        result[owner_id].push_back(std::move(r));
    }
    return result;
}

// Eager load belongs_to: for a list of Owned models, fetch all Owners in one
// query and return a map from owner_id → Owner.
template<typename Owner, typename Owned>
std::unordered_map<int64_t, Owner>
eager_load_belongs_to(Connection &conn,
                       const std::vector<Owned> &owned_list,
                       const std::string &foreign_key = "") {
    if (owned_list.empty()) return {};
    std::string fk = foreign_key.empty()
        ? (Owner::table() + "_id")
        : foreign_key;

    std::string in_clause;
    std::vector<Value> ids;
    std::unordered_set<int64_t> seen;
    for (const auto &o : owned_list) {
        int64_t oid = o.integer(fk);
        if (seen.insert(oid).second) {
            if (!in_clause.empty()) in_clause += ",";
            in_clause += "?";
            ids.push_back(Value{oid});
        }
    }
    auto rows_raw = conn.select(
        "SELECT * FROM " + Owner::table() + " WHERE id IN (" + in_clause + ")",
        ids);

    std::unordered_map<int64_t, Owner> result;
    for (auto &row : rows_raw) {
        Owner o;
        o.load_from_row(row);
        result[o.id()] = std::move(o);
    }
    return result;
}

// ---------------------------------------------------------------------------
// Polymorphic has-one (morph_one)
// Returns the first Related row where morph_name_type == owner.table_name()
// and morph_name_id == owner.id().
// Column convention: morph_name + "_type" and morph_name + "_id"
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::optional<Related> morph_one(Connection &conn,
                                   const Owner &owner,
                                   const std::string &morph_name) {
    std::string type_col = morph_name + "_type";
    std::string id_col   = morph_name + "_id";
    auto row = conn.select_one(
        "SELECT * FROM " + Related::table() +
        " WHERE " + type_col + " = ? AND " + id_col + " = ? LIMIT 1",
        {Value{owner.table_name()}, Value{owner.id()}});
    if (!row) return std::nullopt;
    Related r;
    r.load_from_row(*row);
    return r;
}

// ---------------------------------------------------------------------------
// Polymorphic has-many (morph_many)
// Returns all Related rows where morph_name_type == owner.table_name()
// and morph_name_id == owner.id().
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::vector<Related> morph_many(Connection &conn,
                                 const Owner &owner,
                                 const std::string &morph_name) {
    std::string type_col = morph_name + "_type";
    std::string id_col   = morph_name + "_id";
    auto rows = conn.select(
        "SELECT * FROM " + Related::table() +
        " WHERE " + type_col + " = ? AND " + id_col + " = ?",
        {Value{owner.table_name()}, Value{owner.id()}});
    std::vector<Related> result;
    for (auto &row : rows) {
        Related r;
        r.load_from_row(row);
        result.push_back(std::move(r));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Polymorphic belongs-to (morph_to)
// Reads owned.morph_name_type and owned.morph_name_id; loads Owner only if
// the type column matches Owner::table(). Returns nullopt on type mismatch.
// ---------------------------------------------------------------------------
template<typename Owner, typename Owned>
std::optional<Owner> morph_to(Connection &conn,
                                const Owned &owned,
                                const std::string &morph_name) {
    std::string type_col = morph_name + "_type";
    std::string id_col   = morph_name + "_id";
    std::string actual_type = owned.string(type_col);
    if (actual_type != Owner::table()) return std::nullopt;
    int64_t owner_id = owned.integer(id_col);
    return Owner::find(conn, owner_id);
}

// ---------------------------------------------------------------------------
// Polymorphic many-to-many (morph_to_many)
// Many-to-many via a polymorphic pivot table.
//   pivot       — pivot table name (e.g. "taggables")
//   morph_name  — base of the polymorphic columns (e.g. "taggable")
//   related_key — column in pivot pointing to Related pk (e.g. "tag_id")
// The pivot table must have: morph_name_type, morph_name_id, related_key
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::vector<Related> morph_to_many(Connection &conn,
                                    const Owner &owner,
                                    const std::string &pivot,
                                    const std::string &morph_name,
                                    const std::string &related_key) {
    std::string type_col = morph_name + "_type";
    std::string id_col   = morph_name + "_id";
    auto rows = conn.select(
        "SELECT " + related_key + " FROM " + pivot +
        " WHERE " + type_col + " = ? AND " + id_col + " = ?",
        {Value{owner.table_name()}, Value{owner.id()}});
    std::vector<Related> result;
    for (const auto &row : rows) {
        int64_t rid = as_int(row[related_key]);
        auto r = Related::find(conn, rid);
        if (r) result.push_back(std::move(*r));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Eager load: morph_many (batch)
// For a list of Owner models of the same type, fetch all Related in one query.
// Returns map from owner.id() -> vector<Related>.
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::unordered_map<int64_t, std::vector<Related>>
eager_load_morph_many(Connection &conn,
                       const std::vector<Owner> &owners,
                       const std::string &morph_name) {
    if (owners.empty()) return {};
    std::string type_col = morph_name + "_type";
    std::string id_col   = morph_name + "_id";
    std::string morph_type = owners.front().table_name();

    std::string in_clause;
    std::vector<Value> bindings;
    bindings.push_back(Value{morph_type});
    for (const auto &o : owners) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        bindings.push_back(Value{o.id()});
    }
    auto rows_raw = conn.select(
        "SELECT * FROM " + Related::table() +
        " WHERE " + type_col + " = ? AND " + id_col + " IN (" + in_clause + ")",
        bindings);

    std::unordered_map<int64_t, std::vector<Related>> result;
    for (auto &row : rows_raw) {
        Related r;
        r.load_from_row(row);
        int64_t owner_id = as_int(row[id_col]);
        result[owner_id].push_back(std::move(r));
    }
    return result;
}

// ---------------------------------------------------------------------------
// has_many_through<Final, Through, Source>
// Two-step join: Source -> Through (via through_fk on Through) ->
//               Final (via final_fk on Final pointing to Through.id).
// Example: Country has many Posts through Users
//   has_many_through<Post, User>(conn, country, "country_id", "user_id")
// ---------------------------------------------------------------------------
template<typename Final, typename Through, typename Source>
std::vector<Final> has_many_through(Connection &conn,
                                     const Source &source,
                                     const std::string &through_fk = "",
                                     const std::string &final_fk = "") {
    std::string t_fk = through_fk.empty()
        ? (source.table_name() + "_id") : through_fk;
    std::string f_fk = final_fk.empty()
        ? (Through::table() + "_id") : final_fk;

    // Step 1: load intermediate IDs
    auto through_rows = conn.select(
        "SELECT id FROM " + Through::table() + " WHERE " + t_fk + " = ?",
        {Value{source.id()}});
    if (through_rows.empty()) return {};

    // Step 2: load Final records matching any Through id
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &row : through_rows) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{as_int(row["id"])});
    }
    auto final_rows = conn.select(
        "SELECT * FROM " + Final::table() + " WHERE " + f_fk +
        " IN (" + in_clause + ")",
        ids);

    std::vector<Final> result;
    for (auto &row : final_rows) {
        Final f;
        f.load_from_row(row);
        result.push_back(std::move(f));
    }
    return result;
}

// has_one_through: like has_many_through but returns only the first result.
template<typename Final, typename Through, typename Source>
std::optional<Final> has_one_through(Connection &conn,
                                      const Source &source,
                                      const std::string &through_fk = "",
                                      const std::string &final_fk = "") {
    auto many = has_many_through<Final, Through>(conn, source, through_fk, final_fk);
    if (many.empty()) return std::nullopt;
    return many.front();
}

// ---------------------------------------------------------------------------
// count_related<Related>
// Batch COUNT(*) query: returns a map from owner.id() → number of Related
// rows with foreign_key matching. One SQL query for all owners.
// Example:
//   auto counts = rel::count_related<Comment>(conn, posts, "post_id");
//   int64_t n = counts.count(post.id()) ? counts.at(post.id()) : 0;
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::unordered_map<int64_t, int64_t>
count_related(Connection &conn,
              const std::vector<Owner> &owners,
              const std::string &foreign_key = "") {
    if (owners.empty()) return {};
    std::string fk = foreign_key.empty()
        ? (owners.front().table_name() + "_id")
        : foreign_key;

    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &o : owners) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{o.id()});
    }

    auto rows = conn.select(
        "SELECT " + fk + ", COUNT(*) AS cnt FROM " + Related::table() +
        " WHERE " + fk + " IN (" + in_clause + ") GROUP BY " + fk,
        ids);

    std::unordered_map<int64_t, int64_t> result;
    for (const auto &row : rows)
        result[as_int(row[fk])] = as_int(row["cnt"]);
    return result;
}

// ---------------------------------------------------------------------------
// attach / detach / sync / toggle — pivot table operations for belongs_to_many
// ---------------------------------------------------------------------------
template<typename Owner>
void attach(Connection &conn, const Owner &owner,
            const std::string &pivot_table,
            const std::string &local_key,
            const std::string &foreign_key,
            int64_t related_id,
            const std::vector<std::pair<std::string, Value>> &extra = {}) {
    std::string cols = local_key + ", " + foreign_key;
    std::string placeholders = "?, ?";
    std::vector<Value> vals{Value{owner.id()}, Value{related_id}};
    for (const auto &[k, v] : extra) {
        cols += ", " + k;
        placeholders += ", ?";
        vals.push_back(v);
    }
    conn.insert("INSERT OR IGNORE INTO " + pivot_table +
                " (" + cols + ") VALUES (" + placeholders + ")", vals);
}

template<typename Owner>
void attach(Connection &conn, const Owner &owner,
            const std::string &pivot_table,
            const std::string &local_key,
            const std::string &foreign_key,
            const std::vector<int64_t> &related_ids) {
    for (auto id : related_ids)
        attach(conn, owner, pivot_table, local_key, foreign_key, id);
}

template<typename Owner>
void detach(Connection &conn, const Owner &owner,
            const std::string &pivot_table,
            const std::string &local_key,
            const std::string &foreign_key,
            int64_t related_id) {
    conn.execute("DELETE FROM " + pivot_table +
                 " WHERE " + local_key + " = ? AND " + foreign_key + " = ?",
                 {Value{owner.id()}, Value{related_id}});
}

template<typename Owner>
void detach(Connection &conn, const Owner &owner,
            const std::string &pivot_table,
            const std::string &local_key,
            const std::string &foreign_key,
            const std::vector<int64_t> &related_ids) {
    for (auto id : related_ids)
        detach(conn, owner, pivot_table, local_key, foreign_key, id);
}

// Detach all related records.
template<typename Owner>
void detach_all(Connection &conn, const Owner &owner,
                const std::string &pivot_table,
                const std::string &local_key) {
    conn.execute("DELETE FROM " + pivot_table +
                 " WHERE " + local_key + " = ?",
                 {Value{owner.id()}});
}

// Sync: match pivot table to exactly these related IDs.
template<typename Owner>
void sync(Connection &conn, const Owner &owner,
          const std::string &pivot_table,
          const std::string &local_key,
          const std::string &foreign_key,
          const std::vector<int64_t> &related_ids) {
    // Get current
    auto rows = conn.select(
        "SELECT " + foreign_key + " FROM " + pivot_table +
        " WHERE " + local_key + " = ?", {Value{owner.id()}});
    std::unordered_set<int64_t> current;
    for (const auto &r : rows) current.insert(as_int(r[foreign_key]));

    std::unordered_set<int64_t> desired(related_ids.begin(), related_ids.end());

    // Detach removed
    for (auto id : current)
        if (!desired.count(id))
            detach(conn, owner, pivot_table, local_key, foreign_key, id);
    // Attach added
    for (auto id : desired)
        if (!current.count(id))
            attach(conn, owner, pivot_table, local_key, foreign_key, id);
}

// Toggle: attach if missing, detach if present.
template<typename Owner>
void toggle(Connection &conn, const Owner &owner,
            const std::string &pivot_table,
            const std::string &local_key,
            const std::string &foreign_key,
            const std::vector<int64_t> &related_ids) {
    auto rows = conn.select(
        "SELECT " + foreign_key + " FROM " + pivot_table +
        " WHERE " + local_key + " = ?", {Value{owner.id()}});
    std::unordered_set<int64_t> current;
    for (const auto &r : rows) current.insert(as_int(r[foreign_key]));

    for (auto id : related_ids) {
        if (current.count(id))
            detach(conn, owner, pivot_table, local_key, foreign_key, id);
        else
            attach(conn, owner, pivot_table, local_key, foreign_key, id);
    }
}

// ---------------------------------------------------------------------------
// associate / dissociate — for belongs_to relationships
// ---------------------------------------------------------------------------
template<typename Child, typename Parent>
void associate(Connection &conn, Child &child,
               const Parent &parent,
               const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (parent.table_name() + "_id")
        : foreign_key;
    child.fill(fk, Value{parent.id()});
    child.save(conn);
}

template<typename Child>
void dissociate(Connection &conn, Child &child,
                const std::string &foreign_key) {
    child.fill(foreign_key, Value{nullptr});
    child.save(conn);
}

// ---------------------------------------------------------------------------
// save_many / create_many — bulk create related models
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
std::vector<Related> save_many(Connection &conn,
                               const Owner &owner,
                               std::vector<Related> &models,
                               const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (owner.table_name() + "_id")
        : foreign_key;
    for (auto &m : models) {
        m.fill(fk, Value{owner.id()});
        m.save(conn);
    }
    return models;
}

template<typename Related, typename Owner>
std::vector<Related> create_many(Connection &conn,
                                  const Owner &owner,
                                  const std::vector<std::vector<std::pair<std::string, Value>>> &records,
                                  const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (owner.table_name() + "_id")
        : foreign_key;
    std::vector<Related> result;
    for (const auto &attrs : records) {
        Related m;
        m.fill(fk, Value{owner.id()});
        for (const auto &[k, v] : attrs) m.fill(k, v);
        m.save(conn);
        result.push_back(std::move(m));
    }
    return result;
}

// ---------------------------------------------------------------------------
// has / doesnt_have — existence checks for relationships
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
bool has(Connection &conn, const Owner &owner, const std::string &foreign_key = "") {
    std::string fk = foreign_key.empty()
        ? (owner.table_name() + "_id")
        : foreign_key;
    return conn.exists(
        "SELECT 1 FROM " + Related::table() +
        " WHERE " + fk + " = ?",
        {Value{owner.id()}});
}

template<typename Related, typename Owner>
bool doesnt_have(Connection &conn, const Owner &owner, const std::string &foreign_key = "") {
    return !has<Related>(conn, owner, foreign_key);
}

// ---------------------------------------------------------------------------
// where_has — query models that have a matching related record
// E.g., "find all users who have at least one post with status='published'"
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
ModelBuilder<Owner> where_has(Connection &conn,
                              const std::string &foreign_key = "",
                              const std::string &condition = "",
                              std::vector<Value> bindings = {}) {
    std::string fk = foreign_key.empty()
        ? (Owner::table() + "_id")
        : foreign_key;

    std::string subquery = "SELECT 1 FROM " + Related::table() +
                           " WHERE " + Related::table() + "." + fk +
                           " = " + Owner::table() + ".id";
    if (!condition.empty())
        subquery += " AND " + condition;

    auto builder = Owner::query(conn);
    std::string where_clause = "EXISTS (" + subquery + ")";
    builder.where(where_clause, std::move(bindings));
    return builder;
}

template<typename Related, typename Owner>
ModelBuilder<Owner> where_doesnt_have(Connection &conn,
                                      const std::string &foreign_key = "",
                                      const std::string &condition = "",
                                      std::vector<Value> bindings = {}) {
    std::string fk = foreign_key.empty()
        ? (Owner::table() + "_id")
        : foreign_key;

    std::string subquery = "SELECT 1 FROM " + Related::table() +
                           " WHERE " + Related::table() + "." + fk +
                           " = " + Owner::table() + ".id";
    if (!condition.empty())
        subquery += " AND " + condition;

    auto builder = Owner::query(conn);
    builder.where("NOT EXISTS (" + subquery + ")", std::move(bindings));
    return builder;
}

// ---------------------------------------------------------------------------
// with_sum / with_min / with_max / with_avg — aggregate eager loading
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
void with_sum(Connection &conn, std::vector<Owner> &models,
              const std::string &column, const std::string &alias,
              const std::string &foreign_key = "") {
    if (models.empty()) return;
    std::string fk = foreign_key.empty()
        ? (models.front().table_name() + "_id") : foreign_key;
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &m : models) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{m.id()});
    }
    auto rows = conn.select(
        "SELECT " + fk + ", SUM(" + column + ") AS agg FROM " + Related::table() +
        " WHERE " + fk + " IN (" + in_clause + ") GROUP BY " + fk, ids);
    std::unordered_map<int64_t, double> aggs;
    for (const auto &r : rows) aggs[as_int(r[fk])] = as_real(r["agg"]);
    for (auto &m : models)
        m.fill(alias, Value{aggs.count(m.id()) ? aggs.at(m.id()) : 0.0});
}

template<typename Related, typename Owner>
void with_min(Connection &conn, std::vector<Owner> &models,
              const std::string &column, const std::string &alias,
              const std::string &foreign_key = "") {
    if (models.empty()) return;
    std::string fk = foreign_key.empty()
        ? (models.front().table_name() + "_id") : foreign_key;
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &m : models) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{m.id()});
    }
    auto rows = conn.select(
        "SELECT " + fk + ", MIN(" + column + ") AS agg FROM " + Related::table() +
        " WHERE " + fk + " IN (" + in_clause + ") GROUP BY " + fk, ids);
    for (auto &m : models) m.fill(alias, Value{nullptr}); // default null
    for (const auto &r : rows) {
        int64_t owner_id = as_int(r[fk]);
        for (auto &m : models)
            if (m.id() == owner_id) { m.fill(alias, r["agg"]); break; }
    }
}

template<typename Related, typename Owner>
void with_max(Connection &conn, std::vector<Owner> &models,
              const std::string &column, const std::string &alias,
              const std::string &foreign_key = "") {
    if (models.empty()) return;
    std::string fk = foreign_key.empty()
        ? (models.front().table_name() + "_id") : foreign_key;
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &m : models) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{m.id()});
    }
    auto rows = conn.select(
        "SELECT " + fk + ", MAX(" + column + ") AS agg FROM " + Related::table() +
        " WHERE " + fk + " IN (" + in_clause + ") GROUP BY " + fk, ids);
    for (auto &m : models) m.fill(alias, Value{nullptr});
    for (const auto &r : rows) {
        int64_t owner_id = as_int(r[fk]);
        for (auto &m : models)
            if (m.id() == owner_id) { m.fill(alias, r["agg"]); break; }
    }
}

template<typename Related, typename Owner>
void with_avg(Connection &conn, std::vector<Owner> &models,
              const std::string &column, const std::string &alias,
              const std::string &foreign_key = "") {
    if (models.empty()) return;
    std::string fk = foreign_key.empty()
        ? (models.front().table_name() + "_id") : foreign_key;
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &m : models) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{m.id()});
    }
    auto rows = conn.select(
        "SELECT " + fk + ", AVG(" + column + ") AS agg FROM " + Related::table() +
        " WHERE " + fk + " IN (" + in_clause + ") GROUP BY " + fk, ids);
    std::unordered_map<int64_t, double> aggs;
    for (const auto &r : rows) aggs[as_int(r[fk])] = as_real(r["agg"]);
    for (auto &m : models)
        m.fill(alias, Value{aggs.count(m.id()) ? aggs.at(m.id()) : 0.0});
}

// ---------------------------------------------------------------------------
// with_exists — adds a boolean attribute indicating if related records exist
// ---------------------------------------------------------------------------
template<typename Related, typename Owner>
void with_exists(Connection &conn, std::vector<Owner> &models,
                 const std::string &alias,
                 const std::string &foreign_key = "") {
    if (models.empty()) return;
    std::string fk = foreign_key.empty()
        ? (models.front().table_name() + "_id") : foreign_key;
    std::string in_clause;
    std::vector<Value> ids;
    for (const auto &m : models) {
        if (!in_clause.empty()) in_clause += ",";
        in_clause += "?";
        ids.push_back(Value{m.id()});
    }
    auto rows = conn.select(
        "SELECT DISTINCT " + fk + " FROM " + Related::table() +
        " WHERE " + fk + " IN (" + in_clause + ")", ids);
    std::unordered_set<int64_t> has_related;
    for (const auto &r : rows) has_related.insert(as_int(r[fk]));
    for (auto &m : models)
        m.fill(alias, Value{has_related.count(m.id()) ? int64_t{1} : int64_t{0}});
}

} // namespace caramel::db::relations
