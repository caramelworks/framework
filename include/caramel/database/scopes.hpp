#pragma once
// caramel/database/scopes.hpp — Model scopes, soft deletes and observers
//
// Provides:
//
// 1. SoftDeletes<Derived> CRTP mixin — adds soft-delete behaviour
//    - soft_delete(conn)   — sets deleted_at to now, saves
//    - restore(conn)       — clears deleted_at, saves
//    - is_trashed()        — true if deleted_at is set
//    - SoftDeletes::query_with_trashed(conn)   — includes soft-deleted rows
//    - SoftDeletes::query_only_trashed(conn)   — only soft-deleted rows
//    - SoftDeletes::query(conn)                — excludes soft-deleted rows
//    (Note: the Model::query() baseline is NOT overridden here to stay
//     non-intrusive; users call SoftDeletes<D>::scoped_query(conn) instead.)
//
// 2. ObserverBus<M> — static per-type event bus
//    - ObserverBus<M>::on_creating/created/updating/updated/deleting/deleted
//    - ObserverBus<M>::fire_creating(m) etc.
//    - ObserverBus<M>::clear_all()     — reset for testing
//
// 3. ScopedQuery<M> — wraps ModelBuilder<M> and applies named scopes
//    - ScopedQuery<M>::scope(name, fn) — register a scope
//    - ScopedQuery<M>::apply(name)     — apply it

#include <caramel/database/model.hpp>
#include <caramel/support/time.hpp>
#include <chrono>
#include <ctime>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel::db {

// ---------------------------------------------------------------------------
// ObserverBus<M> — per-model-type event hooks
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
    static void on_creating (Hook h) { instance().creating_.push_back(std::move(h)); }
    static void on_created  (Hook h) { instance().created_.push_back(std::move(h)); }
    static void on_updating (Hook h) { instance().updating_.push_back(std::move(h)); }
    static void on_updated  (Hook h) { instance().updated_.push_back(std::move(h)); }
    static void on_deleting (Hook h) { instance().deleting_.push_back(std::move(h)); }
    static void on_deleted  (Hook h) { instance().deleted_.push_back(std::move(h)); }

    static void fire_creating (M &m) { for (auto &h : instance().creating_)  h(m); }
    static void fire_created  (M &m) { for (auto &h : instance().created_)   h(m); }
    static void fire_updating (M &m) { for (auto &h : instance().updating_)  h(m); }
    static void fire_updated  (M &m) { for (auto &h : instance().updated_)   h(m); }
    static void fire_deleting (M &m) { for (auto &h : instance().deleting_)  h(m); }
    static void fire_deleted  (M &m) { for (auto &h : instance().deleted_)   h(m); }

    static void clear_all() {
        auto &b = instance();
        b.creating_.clear(); b.created_.clear();
        b.updating_.clear(); b.updated_.clear();
        b.deleting_.clear(); b.deleted_.clear();
    }

private:
    ObserverBus() = default;
    std::vector<Hook> creating_, created_, updating_, updated_, deleting_, deleted_;
};

// ---------------------------------------------------------------------------
// SoftDeletes<Derived> CRTP mixin
//
// Derived must inherit both Model<Derived> and SoftDeletes<Derived>.
// The model's table must have a nullable "deleted_at" TEXT column.
// ---------------------------------------------------------------------------
template<typename Derived>
class SoftDeletes {
public:
    // Soft-delete this record (set deleted_at to now)
    void soft_delete(Connection &conn) {
        auto *self = static_cast<Derived *>(this);
        if (!self->exists())
            throw std::logic_error("SoftDeletes::soft_delete: model not persisted");
        auto now_str = CarbonTime::now().to_iso8601();
        self->fill("deleted_at", Value{now_str});
        self->save(conn);
    }

    // Restore a soft-deleted record (clear deleted_at)
    void restore(Connection &conn) {
        auto *self = static_cast<Derived *>(this);
        self->fill("deleted_at", Value{});  // null
        self->save(conn);
    }

    // True if deleted_at column is set (non-empty)
    bool is_trashed() const {
        const auto *self = static_cast<const Derived *>(this);
        try {
            std::string da = self->string("deleted_at");
            return !da.empty();
        } catch (...) { return false; }
    }

    // Query excluding soft-deleted rows
    static ModelBuilder<Derived> scoped_query(Connection &conn) {
        return Derived::query(conn).where("deleted_at IS NULL",
                                          std::vector<Value>{});
    }

    // Query including soft-deleted rows
    static ModelBuilder<Derived> query_with_trashed(Connection &conn) {
        return Derived::query(conn);
    }

    // Query only soft-deleted rows
    static ModelBuilder<Derived> query_only_trashed(Connection &conn) {
        return Derived::query(conn).where("deleted_at IS NOT NULL",
                                          std::vector<Value>{});
    }
};

// ---------------------------------------------------------------------------
// ScopedModelBuilder<M> — ModelBuilder wrapper that supports named scopes
// ---------------------------------------------------------------------------
template<typename M>
class ScopedModelBuilder {
public:
    using ScopeFn = std::function<void(ModelBuilder<M> &)>;

    explicit ScopedModelBuilder(ModelBuilder<M> builder)
        : builder_(std::move(builder)) {}

    // Apply a scope function inline
    ScopedModelBuilder &apply(ScopeFn fn) {
        fn(builder_);
        return *this;
    }

    // Delegate common query methods
    ScopedModelBuilder &where(const std::string &col, const Value &val) {
        builder_.where(col, val); return *this;
    }
    ScopedModelBuilder &order_by(const std::string &col, bool asc = true) {
        builder_.order_by(col, asc); return *this;
    }
    ScopedModelBuilder &limit(int64_t n)  { builder_.limit(n);  return *this; }
    ScopedModelBuilder &offset(int64_t n) { builder_.offset(n); return *this; }

    std::vector<M> get()           { return builder_.get(); }
    std::optional<M> first()       { return builder_.first(); }
    int64_t count()                { return builder_.count(); }
    bool exists()                  { return builder_.exists(); }

private:
    ModelBuilder<M> builder_;
};

} // namespace caramel::db
