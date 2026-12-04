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
// 2. ObserverBus<M> — static per-type event bus (defined in model.hpp)
//    - ObserverBus<M>::on_saving/saved/creating/created/updating/updated/deleting/deleted
//    - ObserverBus<M>::fire_saving(m) etc.
//    - ObserverBus<M>::clear_all()     — reset for testing
//    Events fire automatically when Model::save() / Model::delete_() are called.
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
// ObserverBus is defined in model.hpp and is part of caramel::db namespace.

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
