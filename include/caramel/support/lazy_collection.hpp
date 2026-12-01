#pragma once
// caramel/support/lazy_collection.hpp
// Laravel LazyCollection — a lazily-evaluated, generator-based collection.
//
// Values are produced on demand via a std::function generator that yields
// optional<T> values (nullopt signals exhaustion). This avoids materialising
// the full sequence into memory at once and enables infinite ranges.
//
// Usage:
//   auto lc = LazyCollection<int>::range(1, 1000000)
//                 .filter([](int n){ return n % 2 == 0; })
//                 .map([](int n){ return n * n; })
//                 .take(5)
//                 .all();   // → {4, 16, 36, 64, 100}
//
//   // Infinite natural numbers
//   auto nats = LazyCollection<int>::from_generator([n=0]() mutable
//       -> std::optional<int> { return n++; });

#include <caramel/support/collection.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel {

template <typename T>
class LazyCollection {
public:
    using Generator = std::function<std::optional<T>()>;

    // ---- construction ----

    // From an explicit generator callable
    static LazyCollection from_generator(Generator gen) {
        return LazyCollection(std::move(gen));
    }

    // From an existing vector (wraps it in a generator)
    static LazyCollection from(std::vector<T> items) {
        return from_generator([items = std::move(items), i = std::size_t{0}]() mutable
                              -> std::optional<T> {
            if (i >= items.size()) return std::nullopt;
            return items[i++];
        });
    }

    // From an initializer_list
    static LazyCollection of(std::initializer_list<T> items) {
        return from(std::vector<T>(items));
    }

    // Integer range [start, end) — half-open
    static LazyCollection range(T start, T end, T step = T{1}) {
        return from_generator([start, end, step, cur = start]() mutable
                              -> std::optional<T> {
            if (cur >= end) return std::nullopt;
            T val = cur;
            cur += step;
            return val;
        });
    }

    // Integer range [start, end] — inclusive
    static LazyCollection range_inclusive(T start, T end, T step = T{1}) {
        return range(start, end + step, step);
    }

    // Infinite generator: 0, 1, 2, …
    static LazyCollection times(std::function<T(int64_t)> fn) {
        return from_generator([fn, n = int64_t{0}]() mutable -> std::optional<T> {
            return fn(n++);
        });
    }

    // ---- transforms (lazy — return a new LazyCollection) ----

    LazyCollection filter(std::function<bool(const T &)> pred) const {
        auto gen = gen_;
        return from_generator([gen, pred]() mutable -> std::optional<T> {
            while (true) {
                auto v = gen();
                if (!v) return std::nullopt;
                if (pred(*v)) return v;
            }
        });
    }

    template <typename U>
    LazyCollection<U> map(std::function<U(const T &)> fn) const {
        auto gen = gen_;
        return LazyCollection<U>::from_generator([gen, fn]() mutable -> std::optional<U> {
            auto v = gen();
            if (!v) return std::nullopt;
            return fn(*v);
        });
    }

    // map to same type (convenience, avoids template argument)
    LazyCollection map_self(std::function<T(const T &)> fn) const {
        return map<T>(fn);
    }

    LazyCollection take(int64_t n) const {
        auto gen = gen_;
        return from_generator([gen, n, taken = int64_t{0}]() mutable -> std::optional<T> {
            if (taken >= n) return std::nullopt;
            auto v = gen();
            if (!v) return std::nullopt;
            ++taken;
            return v;
        });
    }

    LazyCollection skip(int64_t n) const {
        auto gen = gen_;
        return from_generator([gen, n, skipped = int64_t{0}]() mutable -> std::optional<T> {
            while (skipped < n) {
                if (!gen()) return std::nullopt;
                ++skipped;
            }
            return gen();
        });
    }

    LazyCollection take_while(std::function<bool(const T &)> pred) const {
        auto gen = gen_;
        return from_generator([gen, pred, done = false]() mutable -> std::optional<T> {
            if (done) return std::nullopt;
            auto v = gen();
            if (!v || !pred(*v)) { done = true; return std::nullopt; }
            return v;
        });
    }

    LazyCollection skip_while(std::function<bool(const T &)> pred) const {
        auto gen = gen_;
        return from_generator([gen, pred, skipping = true]() mutable -> std::optional<T> {
            while (skipping) {
                auto v = gen();
                if (!v) return std::nullopt;
                if (!pred(*v)) { skipping = false; return v; }
            }
            return gen();
        });
    }

    // flat_map — fn returns a vector<U> for each T
    template <typename U>
    LazyCollection<U> flat_map(std::function<std::vector<U>(const T &)> fn) const {
        auto gen = gen_;
        return LazyCollection<U>::from_generator(
            [gen, fn, buf = std::vector<U>{}, idx = std::size_t{0}]() mutable
            -> std::optional<U> {
                while (true) {
                    if (idx < buf.size()) return buf[idx++];
                    // need more items
                    auto v = gen();
                    if (!v) return std::nullopt;
                    buf = fn(*v);
                    idx = 0;
                }
            });
    }

    // chunk — produce Collection<T> chunks of size n
    LazyCollection<Collection<T>> chunk(int64_t size) const {
        auto gen = gen_;
        return LazyCollection<Collection<T>>::from_generator(
            [gen, size, done = false]() mutable -> std::optional<Collection<T>> {
                if (done) return std::nullopt;
                std::vector<T> buf;
                for (int64_t i = 0; i < size; ++i) {
                    auto v = gen();
                    if (!v) { done = true; break; }
                    buf.push_back(std::move(*v));
                }
                if (buf.empty()) return std::nullopt;
                return Collection<T>(std::move(buf));
            });
    }

    // unique — emit each value at most once (requires T be hashable or ==)
    // Uses a vector scan; for large sequences prefer sorted unique
    LazyCollection unique() const {
        auto gen = gen_;
        return from_generator([gen, seen = std::vector<T>{}]() mutable -> std::optional<T> {
            while (true) {
                auto v = gen();
                if (!v) return std::nullopt;
                bool found = false;
                for (auto &s : seen)
                    if (s == *v) { found = true; break; }
                if (!found) { seen.push_back(*v); return v; }
            }
        });
    }

    // ---- terminal operations ----

    // Materialise all remaining values into a vector
    std::vector<T> all() const {
        std::vector<T> result;
        auto gen = gen_;
        while (auto v = gen()) result.push_back(std::move(*v));
        return result;
    }

    // Materialise into a Collection<T>
    Collection<T> collect() const {
        return Collection<T>(all());
    }

    // Count remaining values
    int64_t count() const {
        int64_t n = 0;
        auto gen = gen_;
        while (gen()) ++n;
        return n;
    }

    // first / last
    std::optional<T> first() const {
        auto gen = gen_;
        return gen();
    }

    std::optional<T> first(std::function<bool(const T &)> pred) const {
        auto gen = gen_;
        while (auto v = gen())
            if (pred(*v)) return v;
        return std::nullopt;
    }

    std::optional<T> last() const {
        auto gen = gen_;
        std::optional<T> last_val;
        while (auto v = gen()) last_val = v;
        return last_val;
    }

    // each — consume all, applying fn
    void each(std::function<void(const T &)> fn) const {
        auto gen = gen_;
        while (auto v = gen()) fn(*v);
    }

    // reduce / fold
    template <typename U>
    U reduce(U initial, std::function<U(U, const T &)> fn) const {
        auto gen = gen_;
        U acc = std::move(initial);
        while (auto v = gen()) acc = fn(std::move(acc), *v);
        return acc;
    }

    bool any(std::function<bool(const T &)> pred) const {
        auto gen = gen_;
        while (auto v = gen()) if (pred(*v)) return true;
        return false;
    }

    bool all_match(std::function<bool(const T &)> pred) const {
        auto gen = gen_;
        while (auto v = gen()) if (!pred(*v)) return false;
        return true;
    }

    bool contains(const T &val) const {
        return any([&val](const T &v){ return v == val; });
    }

    bool is_empty() const { return !first().has_value(); }

private:
    explicit LazyCollection(Generator gen) : gen_(std::move(gen)) {}

    mutable Generator gen_;

    template <typename U> friend class LazyCollection;
};

// Convenience alias
template <typename T>
using Lazy = LazyCollection<T>;

} // namespace caramel
