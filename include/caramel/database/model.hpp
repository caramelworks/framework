#pragma once
#include <caramel/database/connection.hpp>
#include <caramel/database/query_builder.hpp>
#include <caramel/database/row.hpp>
#include <caramel/support/json.hpp>
#include <caramel/support/meta.hpp>
#include <functional>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel::db {

// ---------------------------------------------------------------------------
// ObserverBus<M> — static per-model-type event bus
//
// Events fire automatically from Model::save() and Model::delete_():
//   save (new record):      saving → creating → DB INSERT → created → saved
//   save (existing record): saving → updating → DB UPDATE → updated → saved
//   delete_():              deleting → DB DELETE → deleted
//
// Hooks may also be fired manually with fire_*() for advanced use-cases.
// ---------------------------------------------------------------------------
template<typename M>
class ObserverBus {
public:
    using Hook = std::function<void(M &)>;

    static ObserverBus &instance() {
        static ObserverBus bus;
        return bus;
    }

    // Register hooks (multiple hooks per event are supported)
    static void on_saving   (Hook h) { instance().saving_.push_back(std::move(h)); }
    static void on_saved    (Hook h) { instance().saved_.push_back(std::move(h)); }
    static void on_creating (Hook h) { instance().creating_.push_back(std::move(h)); }
    static void on_created  (Hook h) { instance().created_.push_back(std::move(h)); }
    static void on_updating (Hook h) { instance().updating_.push_back(std::move(h)); }
    static void on_updated  (Hook h) { instance().updated_.push_back(std::move(h)); }
    static void on_deleting (Hook h) { instance().deleting_.push_back(std::move(h)); }
    static void on_deleted  (Hook h) { instance().deleted_.push_back(std::move(h)); }

    static void fire_saving   (M &m) { for (auto &h : instance().saving_)   h(m); }
    static void fire_saved    (M &m) { for (auto &h : instance().saved_)    h(m); }
    static void fire_creating (M &m) { for (auto &h : instance().creating_) h(m); }
    static void fire_created  (M &m) { for (auto &h : instance().created_)  h(m); }
    static void fire_updating (M &m) { for (auto &h : instance().updating_) h(m); }
    static void fire_updated  (M &m) { for (auto &h : instance().updated_)  h(m); }
    static void fire_deleting (M &m) { for (auto &h : instance().deleting_) h(m); }
    static void fire_deleted  (M &m) { for (auto &h : instance().deleted_)  h(m); }

    static void clear_all() {
        auto &b = instance();
        b.saving_.clear();   b.saved_.clear();
        b.creating_.clear(); b.created_.clear();
        b.updating_.clear(); b.updated_.clear();
        b.deleting_.clear(); b.deleted_.clear();
    }

private:
    ObserverBus() = default;
    std::vector<Hook> saving_, saved_;
    std::vector<Hook> creating_, created_;
    std::vector<Hook> updating_, updated_;
    std::vector<Hook> deleting_, deleted_;
};

// ---------------------------------------------------------------------------
// Attribute store: a string-keyed map of database Values with dirty tracking
// ---------------------------------------------------------------------------
class AttributeMap {
  public:
    void set(const std::string &key, Value val) {
        auto it = attrs_.find(key);
        if (it == attrs_.end() || !(it->second == val))
            dirty_.insert(key);
        attrs_[key] = std::move(val);
    }
    void set_clean(const std::string &key, Value val) {
        attrs_[key] = std::move(val);
        dirty_.erase(key);
    }
    const Value &get(const std::string &key) const {
        auto it = attrs_.find(key);
        if (it == attrs_.end())
            throw std::out_of_range("Attribute not found: " + key);
        return it->second;
    }
    bool has(const std::string &key) const { return attrs_.count(key) > 0; }
    bool is_dirty(const std::string &key) const { return dirty_.count(key) > 0; }
    bool is_dirty() const { return !dirty_.empty(); }
    const std::set<std::string>& dirty_keys() const { return dirty_; }
    void clean() { dirty_.clear(); }
    const std::unordered_map<std::string, Value> &all() const { return attrs_; }

    // Typed getters (throw on wrong type, return default if null)
    std::string string(const std::string &k,
                       const std::string &def = "") const {
        const auto &v = get(k);
        if (is_null(v)) return def;
        return as_text(v);
    }
    int64_t integer(const std::string &k, int64_t def = 0) const {
        const auto &v = get(k);
        if (is_null(v)) return def;
        return as_int(v);
    }
    double real(const std::string &k, double def = 0.0) const {
        const auto &v = get(k);
        if (is_null(v)) return def;
        return as_real(v);
    }
    bool boolean(const std::string &k, bool def = false) const {
        return integer(k, def ? 1 : 0) != 0;
    }

  private:
    std::unordered_map<std::string, Value> attrs_;
    std::set<std::string> dirty_;
};

// ---------------------------------------------------------------------------
// ModelBase: non-template base used by Builder to avoid deep nesting
// ---------------------------------------------------------------------------
class ModelBase {
  public:
    virtual ~ModelBase() = default;

    bool exists() const { return exists_; }
    int64_t id() const { return attrs_.integer(primary_key()); }

    const Value &operator[](const std::string &key) const { return attrs_.get(key); }
    const Value &attribute(const std::string &key) const { return attrs_.get(key); }

    std::string string(const std::string &k,
                       const std::string &def = "") const { return attrs_.string(k, def); }
    int64_t integer(const std::string &k, int64_t def = 0) const { return attrs_.integer(k, def); }
    double  real(const std::string &k, double def = 0.0)  const { return attrs_.real(k, def); }
    bool    boolean(const std::string &k, bool def = false) const { return attrs_.boolean(k, def); }

    bool is_dirty() const { return attrs_.is_dirty(); }
    bool is_dirty(const std::string &k) const { return attrs_.is_dirty(k); }

    void fill(const std::string &key, Value val) { attrs_.set(key, std::move(val)); }

    // Raw access to build result from a Row
    void load_from_row(const Row &row) {
        for (const auto &col : row.column_names())
            attrs_.set_clean(col, row[col]);
        original_ = attrs_.all();
        changes_.clear();
        exists_ = true;
    }

    virtual std::string table_name() const = 0;
    virtual std::string primary_key() const { return "id"; }

    // Serialize all attributes to a string-keyed map of JSON-encoded values.
    std::unordered_map<std::string, std::string> to_array() const {
        std::unordered_map<std::string, std::string> out;
        for (const auto &[k, v] : attrs_.all())
            out[k] = value_to_json(v);
        return out;
    }

    // Serialize all attributes to a JSON object string.
    std::string to_json() const {
        std::string s = "{";
        bool first = true;
        for (const auto &[k, v] : attrs_.all()) {
            if (!first) s += ',';
            first = false;
            s += meta::json_encode(k);
            s += ':';
            s += value_to_json(v);
        }
        s += '}';
        return s;
    }

  protected:
    AttributeMap attrs_;
    bool exists_ = false;
    std::unordered_map<std::string, Value> original_;
    std::unordered_map<std::string, Value> changes_;

  private:
    static std::string value_to_json(const Value &v) {
        return std::visit([](const auto &x) -> std::string {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>)
                return "null";
            else if constexpr (std::is_same_v<T, int64_t>)
                return meta::json_encode(x);
            else if constexpr (std::is_same_v<T, double>)
                return meta::json_encode(x);
            else if constexpr (std::is_same_v<T, std::string>)
                return meta::json_encode(x);
            else // std::vector<uint8_t> blob — base64 would be ideal but keep simple
                return "null";
        }, v);
    }
};

// ---------------------------------------------------------------------------
// ModelBuilder<M>: query builder that returns M instances
// ---------------------------------------------------------------------------
template <class M>
class ModelBuilder {
  public:
    ModelBuilder(Connection &conn, std::string table, std::string pk)
        : qb_(conn, std::move(table)), pk_(std::move(pk)), conn_(conn) {}

    ModelBuilder &where(const std::string &col, const Value &val) {
        qb_.where(col, val); return *this;
    }
    ModelBuilder &where(const std::string &cond, std::vector<Value> bindings) {
        qb_.where(cond, std::move(bindings)); return *this;
    }
    ModelBuilder &or_where(const std::string &col, const Value &val) {
        qb_.or_where(col, val); return *this;
    }
    ModelBuilder &or_where(const std::string &cond, std::vector<Value> bindings) {
        qb_.or_where(cond, std::move(bindings)); return *this;
    }
    ModelBuilder &where_in(const std::string &col, const std::vector<Value> &vals) {
        qb_.where_in(col, vals); return *this;
    }
    ModelBuilder &where_not_in(const std::string &col, const std::vector<Value> &vals) {
        qb_.where_not_in(col, vals); return *this;
    }
    ModelBuilder &where_null(const std::string &col) {
        qb_.where_null(col); return *this;
    }
    ModelBuilder &where_not_null(const std::string &col) {
        qb_.where_not_null(col); return *this;
    }
    ModelBuilder &where_between(const std::string &col, const Value &min, const Value &max) {
        qb_.where_between(col, min, max); return *this;
    }
    ModelBuilder &where_not_between(const std::string &col, const Value &min, const Value &max) {
        qb_.where_not_between(col, min, max); return *this;
    }
    ModelBuilder &where_like(const std::string &col, const std::string &pattern) {
        qb_.where_like(col, pattern); return *this;
    }
    ModelBuilder &where_column(const std::string &col1, const std::string &op, const std::string &col2) {
        qb_.where_column(col1, op, col2); return *this;
    }
    ModelBuilder &where_column(const std::string &col1, const std::string &col2) {
        qb_.where_column(col1, col2); return *this;
    }
    ModelBuilder &where_date(const std::string &col, const std::string &op, const std::string &val) {
        qb_.where_date(col, op, val); return *this;
    }
    ModelBuilder &where_month(const std::string &col, const std::string &op, const std::string &val) {
        qb_.where_month(col, op, val); return *this;
    }
    ModelBuilder &where_day(const std::string &col, const std::string &op, const std::string &val) {
        qb_.where_day(col, op, val); return *this;
    }
    ModelBuilder &where_year(const std::string &col, const std::string &op, const std::string &val) {
        qb_.where_year(col, op, val); return *this;
    }
    ModelBuilder &order_by(const std::string &col, bool asc = true) {
        qb_.order_by(col, asc); return *this;
    }
    ModelBuilder &order_by_desc(const std::string &col) {
        qb_.order_by_desc(col); return *this;
    }
    ModelBuilder &latest(const std::string &col = "created_at") {
        qb_.latest(col); return *this;
    }
    ModelBuilder &oldest(const std::string &col = "created_at") {
        qb_.oldest(col); return *this;
    }
    ModelBuilder &in_random_order() {
        qb_.in_random_order(); return *this;
    }
    ModelBuilder &limit(int64_t n)  { qb_.limit(n);  return *this; }
    ModelBuilder &offset(int64_t n) { qb_.offset(n); return *this; }

    // --- Aggregates ---
    double sum(const std::string &col) { return qb_.sum(col); }
    double avg(const std::string &col) { return qb_.avg(col); }
    Value min(const std::string &col)  { return qb_.min(col); }
    Value max(const std::string &col)  { return qb_.max(col); }
    std::vector<std::string> pluck(const std::string &col) { return qb_.pluck(col); }
    Value value(const std::string &col) { return qb_.value(col); }

    // --- sole: exactly one result or throw ---
    M sole() {
        auto row = qb_.sole();
        M m;
        m.load_from_row(row);
        return m;
    }

    // --- chunk / chunk_by_id ---
    void chunk(int64_t size, std::function<bool(std::vector<M>)> callback) {
        qb_.chunk(size, [&](std::vector<Row> rows) {
            std::vector<M> models;
            for (const auto &row : rows) {
                M m;
                m.load_from_row(row);
                models.push_back(std::move(m));
            }
            return callback(std::move(models));
        });
    }

    // --- paginate ---
    struct PaginatedResult {
        std::vector<M> data;
        int64_t total;
        int64_t per_page;
        int64_t current_page;
        int64_t last_page;
    };
    PaginatedResult paginate(int64_t per_page = 15, int64_t page = 1) {
        auto raw = qb_.paginate(per_page, page);
        std::vector<M> models;
        for (const auto &row : raw.data) {
            M m;
            m.load_from_row(row);
            models.push_back(std::move(m));
        }
        return {std::move(models), raw.total, raw.per_page, raw.current_page, raw.last_page};
    }

    // --- to_sql ---
    std::string to_sql() const { return qb_.to_sql(); }

    // Conditional chaining: fn(builder) is called only when condition is true.
    template<typename Fn>
    ModelBuilder &when(bool condition, Fn &&fn) {
        if (condition) fn(*this);
        return *this;
    }
    // Inverse of when().
    template<typename Fn>
    ModelBuilder &unless(bool condition, Fn &&fn) {
        return when(!condition, std::forward<Fn>(fn));
    }

    // with_count<Related>(alias, fk):
    // After get(), runs one batch COUNT(*) query grouped by fk and injects
    // the alias + "_count" attribute into each returned model.
    // Example: Post::query(conn).with_count<Comment>("comments","post_id").get()
    //          → each Post has integer("comments_count")
    template<typename Related>
    ModelBuilder &with_count(const std::string &alias,
                              const std::string &foreign_key = "") {
        std::string fk = foreign_key.empty()
            ? (M::table() + "_id")
            : foreign_key;
        std::string attr = alias + "_count";
        post_processors_.push_back(
            [fk, attr](Connection &conn, std::vector<M> &models) {
                if (models.empty()) return;
                std::string in_clause;
                std::vector<Value> ids;
                for (const auto &m : models) {
                    if (!in_clause.empty()) in_clause += ",";
                    in_clause += "?";
                    ids.push_back(Value{m.id()});
                }
                auto rows = conn.select(
                    "SELECT " + fk + ", COUNT(*) AS cnt FROM " +
                    Related::table() + " WHERE " + fk +
                    " IN (" + in_clause + ") GROUP BY " + fk,
                    ids);
                std::unordered_map<int64_t, int64_t> counts;
                for (const auto &row : rows)
                    counts[as_int(row[fk])] = as_int(row["cnt"]);
                for (auto &m : models) {
                    int64_t cnt = counts.count(m.id()) ? counts.at(m.id()) : 0;
                    m.fill(attr, Value{cnt});
                }
            });
        return *this;
    }

    std::vector<M> get() {
        auto rows = qb_.get();
        std::vector<M> result;
        for (const auto &row : rows) {
            M m;
            m.load_from_row(row);
            result.push_back(std::move(m));
        }
        for (auto &proc : post_processors_)
            proc(conn_, result);
        return result;
    }

    std::optional<M> first() {
        auto row = qb_.first();
        if (!row) return std::nullopt;
        M m;
        m.load_from_row(*row);
        return m;
    }

    std::optional<M> find(int64_t id) {
        qb_.where(pk_, id);
        return first();
    }

    int64_t count() { return qb_.count(); }
    bool exists()   { return qb_.exists(); }

    void delete_all() { qb_.delete_(); }

  private:
    using PostProcessor = std::function<void(Connection &, std::vector<M> &)>;

    QueryBuilder qb_;
    std::string pk_;
    Connection &conn_;
    std::vector<PostProcessor> post_processors_;
};

// ---------------------------------------------------------------------------
// Model<Derived>: CRTP base. Derived must define:
//   static std::string table()           — table name
//   static std::string primary_key()     — optional, default "id"
//
// Instances are created by ModelBuilder or directly.
// ---------------------------------------------------------------------------
template <class Derived>
class Model : public ModelBase {
  public:
    std::string table_name() const override { return Derived::table(); }
    std::string primary_key() const override {
        if constexpr (requires { Derived::pk(); })
            return Derived::pk();
        return "id";
    }

    // ---------------------------------------------------------------------------
    // Global scopes — automatically applied to every query() call.
    //
    // Usage:
    //   User::add_global_scope("active", [](auto &qb){ qb.where("active", Value{1}); });
    //   User::query(conn).get();  // includes WHERE active = 1 automatically
    //   User::without_global_scope("active", conn).get();  // bypasses scope
    // ---------------------------------------------------------------------------
    using GlobalScopeCallback = std::function<void(ModelBuilder<Derived> &)>;

    static void add_global_scope(const std::string &name, GlobalScopeCallback cb) {
        global_scopes_()[name] = std::move(cb);
    }
    static void remove_global_scope(const std::string &name) {
        global_scopes_().erase(name);
    }
    static void clear_global_scopes() { global_scopes_().clear(); }

    // --- Static query factory (applies all registered global scopes) ---
    static ModelBuilder<Derived> query(Connection &conn) {
        auto builder = ModelBuilder<Derived>(conn, Derived::table(), pk_name());
        for (auto &[name, cb] : global_scopes_())
            cb(builder);
        return builder;
    }

    // Returns a builder with ALL global scopes bypassed.
    static ModelBuilder<Derived> without_global_scopes(Connection &conn) {
        return ModelBuilder<Derived>(conn, Derived::table(), pk_name());
    }

    // Returns a builder with specific named scopes bypassed.
    static ModelBuilder<Derived> without_global_scope(const std::string &name, Connection &conn) {
        auto builder = ModelBuilder<Derived>(conn, Derived::table(), pk_name());
        for (auto &[n, cb] : global_scopes_()) {
            if (n != name) cb(builder);
        }
        return builder;
    }

    static std::optional<Derived> find(Connection &conn, int64_t id) {
        return query(conn).find(id);
    }

    // Find by ID or throw HttpException(404). Eliminates the common
    // pattern: auto m = Model::find(conn, id); if (!m) abort(404);
    static Derived find_or_fail(Connection &conn, int64_t id) {
        auto result = find(conn, id);
        if (!result)
            throw std::runtime_error("No query results for model.");
        return std::move(*result);
    }

    // find without applying global scopes (e.g. find soft-deleted record)
    static std::optional<Derived> find_unscoped(Connection &conn, int64_t id) {
        return without_global_scopes(conn).find(id);
    }

    static std::vector<Derived> all(Connection &conn) {
        return query(conn).get();
    }

    // Create and persist a new model instance.
    static Derived create(Connection &conn,
                          std::initializer_list<std::pair<std::string, Value>> attrs) {
        Derived m;
        for (const auto &[k, v] : attrs) m.attrs_.set(k, v);
        m.insert(conn);
        return m;
    }

    // Find first record matching attrs or return nullopt.
    static std::optional<Derived> first_where(
        Connection &conn,
        std::initializer_list<std::pair<std::string, Value>> attrs) {
        auto q = query(conn);
        for (const auto &[k, v] : attrs) q.where(k, v);
        return q.first();
    }

    // Find or instantiate (not persisted) a new Derived filled with attrs+extra.
    static Derived first_or_new(
        Connection &conn,
        std::initializer_list<std::pair<std::string, Value>> attrs,
        std::initializer_list<std::pair<std::string, Value>> extra = {}) {
        auto existing = first_where(conn, attrs);
        if (existing) return *existing;
        Derived m;
        for (const auto &[k, v] : attrs) m.attrs_.set(k, v);
        for (const auto &[k, v] : extra) m.attrs_.set(k, v);
        return m;
    }

    // Find or create (and persist) a record matching attrs, with extra values.
    static Derived first_or_create(
        Connection &conn,
        std::initializer_list<std::pair<std::string, Value>> attrs,
        std::initializer_list<std::pair<std::string, Value>> extra = {}) {
        auto existing = first_where(conn, attrs);
        if (existing) return *existing;
        Derived m;
        for (const auto &[k, v] : attrs) m.attrs_.set(k, v);
        for (const auto &[k, v] : extra) m.attrs_.set(k, v);
        m.insert(conn);
        return m;
    }

    // Find first record matching search attrs; update it with values,
    // or create a new record (search + values merged).
    static Derived update_or_create(
        Connection &conn,
        std::initializer_list<std::pair<std::string, Value>> search,
        std::initializer_list<std::pair<std::string, Value>> values) {
        auto existing = first_where(conn, search);
        if (existing) {
            for (const auto &[k, v] : values) existing->attrs_.set(k, v);
            existing->update(conn);
            return *existing;
        }
        Derived m;
        for (const auto &[k, v] : search) m.attrs_.set(k, v);
        for (const auto &[k, v] : values) m.attrs_.set(k, v);
        m.insert(conn);
        return m;
    }

    // --- Persistence ---
    // Insert new row or update existing one based on exists().
    // Lifecycle events fired automatically:
    //   new record:  saving → creating → INSERT → created → saved
    //   existing:    saving → updating → UPDATE → updated → saved
    void save(Connection &conn) {
        auto &self = static_cast<Derived &>(*this);
        ObserverBus<Derived>::fire_saving(self);
        if (exists_) {
            ObserverBus<Derived>::fire_updating(self);
            update(conn);
            ObserverBus<Derived>::fire_updated(self);
        } else {
            ObserverBus<Derived>::fire_creating(self);
            insert(conn);
            ObserverBus<Derived>::fire_created(self);
        }
        ObserverBus<Derived>::fire_saved(self);
    }

    // Delete the record from the DB.
    // Lifecycle events: deleting → DELETE → deleted
    void delete_(Connection &conn) {
        if (!exists_)
            throw std::logic_error("Cannot delete a model that hasn't been persisted");
        auto &self = static_cast<Derived &>(*this);
        ObserverBus<Derived>::fire_deleting(self);
        conn.execute("DELETE FROM " + table_name() + " WHERE " + primary_key() + " = ?",
                     {attrs_.get(primary_key())});
        exists_ = false;
        ObserverBus<Derived>::fire_deleted(self);
    }

    // Reload from DB
    std::optional<Derived> fresh(Connection &conn) const {
        return Derived::find(conn, id());
    }

    // replicate(): unsaved copy of this model without its primary key.
    Derived replicate() const {
        Derived m;
        const std::string pk = primary_key();
        for (const auto &[k, v] : attrs_.all())
            if (k != pk) m.attrs_.set(k, v);
        return m;
    }

    // only(keys): subset of attributes as a {col -> Value} map.
    std::unordered_map<std::string, Value>
    only(std::initializer_list<std::string> keys) const {
        std::unordered_map<std::string, Value> out;
        for (const auto &k : keys)
            if (attrs_.has(k)) out[k] = attrs_.get(k);
        return out;
    }

    // except(keys): all attributes except the given keys.
    std::unordered_map<std::string, Value>
    except(std::initializer_list<std::string> keys) const {
        std::set<std::string> skip(keys.begin(), keys.end());
        std::unordered_map<std::string, Value> out;
        for (const auto &[k, v] : attrs_.all())
            if (!skip.count(k)) out[k] = v;
        return out;
    }

    // increment(col, amount=1): UPDATE col = col + amount WHERE pk = ?
    // Also updates the in-memory value without marking it dirty.
    void increment(Connection &conn, const std::string &col, int64_t amount = 1) {
        conn.execute(
            "UPDATE " + table_name() + " SET " + col + " = " + col +
            " + ? WHERE " + primary_key() + " = ?",
            {Value{amount}, attrs_.get(primary_key())});
        attrs_.set_clean(col, Value{attrs_.integer(col) + amount});
    }

    // decrement(col, amount=1): UPDATE col = col - amount WHERE pk = ?
    void decrement(Connection &conn, const std::string &col, int64_t amount = 1) {
        increment(conn, col, -amount);
    }

    // is_clean(): inverse of is_dirty().
    bool is_clean() const { return !attrs_.is_dirty(); }
    bool is_clean(const std::string &k) const { return !attrs_.is_dirty(k); }

    // --- findMany: find multiple records by ID ---
    static std::vector<Derived> find_many(Connection &conn, const std::vector<int64_t> &ids) {
        if (ids.empty()) return {};
        auto q = query(conn);
        std::vector<Value> vals;
        for (auto id : ids) vals.push_back(Value{id});
        q.where_in(pk_name(), vals);
        return q.get();
    }

    // --- findOr: find or call callback ---
    template <typename Fn>
    static Derived find_or(Connection &conn, int64_t id, Fn &&fn) {
        auto result = find(conn, id);
        if (result) return std::move(*result);
        return fn();
    }

    // --- sole: find exactly one matching record or throw ---
    static Derived sole(Connection &conn,
                        std::initializer_list<std::pair<std::string, Value>> attrs) {
        auto q = query(conn);
        for (const auto &[k, v] : attrs) q.where(k, v);
        q.limit(2);
        auto results = q.get();
        if (results.empty())
            throw std::runtime_error("No records found");
        if (results.size() > 1)
            throw std::runtime_error("Multiple records found when exactly one expected");
        return std::move(results[0]);
    }

    // --- refresh: reload this instance's attributes from DB (mutates in place) ---
    void refresh(Connection &conn) {
        auto fresh_model = Derived::find(conn, id());
        if (fresh_model) {
            attrs_ = fresh_model->attrs_;
            exists_ = true;
        }
    }

    // --- destroy: static delete multiple records by ID ---
    static int64_t destroy(Connection &conn, const std::vector<int64_t> &ids) {
        if (ids.empty()) return 0;
        int64_t count = 0;
        for (auto id : ids) {
            auto m = find(conn, id);
            if (m) { m->delete_(conn); ++count; }
        }
        return count;
    }
    static int64_t destroy(Connection &conn, int64_t id) {
        return destroy(conn, std::vector<int64_t>{id});
    }

    // --- push: save this model and its loaded relations (no-op for relations for now) ---
    void push(Connection &conn) { save(conn); }

    // --- wasChanged / getOriginal / getChanges ---
    bool was_changed() const { return !changes_.empty(); }
    bool was_changed(const std::string &key) const { return changes_.count(key) > 0; }
    const std::unordered_map<std::string, Value> &get_changes() const { return changes_; }
    const std::unordered_map<std::string, Value> &get_original() const { return original_; }

    // Serialize all attributes to a caramel::json::JsonValue object.
    // Integer, real, string and boolean (stored as int) attributes are included;
    // binary blobs are skipped. Null values appear as JSON null.
    // Extra attributes injected by with_count() are included automatically.
    // Note: use to_json() (inherited from ModelBase) to get the JSON string.
    json::JsonValue to_json_value() const {
        json::JsonObject obj;
        for (const auto &[k, v] : attrs_.all()) {
            if (std::holds_alternative<std::nullptr_t>(v)) {
                obj[k] = json::JsonValue{};
            } else if (auto *i = std::get_if<int64_t>(&v)) {
                obj[k] = json::JsonValue{*i};
            } else if (auto *d = std::get_if<double>(&v)) {
                obj[k] = json::JsonValue{*d};
            } else if (auto *s = std::get_if<std::string>(&v)) {
                obj[k] = json::JsonValue{*s};
            }
            // std::vector<uint8_t> (blobs) are skipped
        }
        return json::JsonValue{std::move(obj)};
    }

  private:
    static std::string pk_name() {
        if constexpr (requires { Derived::pk(); })
            return Derived::pk();
        return "id";
    }

    // Per-type static global scope registry.
    static std::unordered_map<std::string, GlobalScopeCallback> &global_scopes_() {
        static std::unordered_map<std::string, GlobalScopeCallback> scopes;
        return scopes;
    }

    void insert(Connection &conn) {
        // Build INSERT from all set attributes (excluding null pk)
        std::vector<std::pair<std::string, Value>> data;
        const std::string pk = primary_key();
        for (const auto &[k, v] : attrs_.all()) {
            if (k == pk && is_null(v)) continue; // skip null pk (auto-increment)
            data.push_back({k, v});
        }
        if (data.empty())
            throw std::logic_error("Cannot insert model with no attributes");
        // Build SQL
        std::string cols, placeholders;
        std::vector<Value> vals;
        for (std::size_t i = 0; i < data.size(); ++i) {
            if (i) { cols += ", "; placeholders += ", "; }
            cols += data[i].first;
            placeholders += "?";
            vals.push_back(data[i].second);
        }
        int64_t new_id = conn.insert(
            "INSERT INTO " + table_name() + " (" + cols + ") VALUES (" + placeholders + ")",
            vals);
        attrs_.set_clean(pk, new_id);
        exists_ = true;
        attrs_.clean();
    }

    void update(Connection &conn) {
        if (!attrs_.is_dirty()) return; // nothing changed
        const std::string pk = primary_key();
        std::string set_clause;
        std::vector<Value> vals;
        for (const auto &k : attrs_.dirty_keys()) {
            if (k == pk) continue;
            if (!set_clause.empty()) set_clause += ", ";
            set_clause += k + " = ?";
            vals.push_back(attrs_.get(k));
            changes_[k] = attrs_.get(k);
        }
        if (set_clause.empty()) return;
        vals.push_back(attrs_.get(pk)); // WHERE binding
        conn.execute(
            "UPDATE " + table_name() + " SET " + set_clause +
            " WHERE " + pk + " = ?", vals);
        original_ = attrs_.all();
        attrs_.clean();
    }
};

} // namespace caramel::db
