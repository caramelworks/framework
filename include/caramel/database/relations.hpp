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

} // namespace caramel::db::relations
