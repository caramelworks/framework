#pragma once
#include <algorithm>
#include <functional>
#include <initializer_list>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace caramel {

// A fluent wrapper around std::vector providing Laravel Collection-style transforms.
template <class T>
class Collection {
  public:
    using value_type = T;
    using iterator = typename std::vector<T>::iterator;
    using const_iterator = typename std::vector<T>::const_iterator;

    Collection() = default;
    explicit Collection(std::vector<T> items) : items_(std::move(items)) {}
    Collection(std::initializer_list<T> items) : items_(items) {}

    // Factory: collect from any iterable range.
    template <class Range>
    static Collection from(Range &&range) {
        return Collection(std::vector<T>(std::begin(range), std::end(range)));
    }

    // Size and empty.
    std::size_t count() const noexcept { return items_.size(); }
    bool empty() const noexcept { return items_.empty(); }

    // Iterate.
    iterator begin() { return items_.begin(); }
    iterator end() { return items_.end(); }
    const_iterator begin() const { return items_.begin(); }
    const_iterator end() const { return items_.end(); }

    // Access.
    T &operator[](std::size_t i) { return items_[i]; }
    const T &operator[](std::size_t i) const { return items_[i]; }
    std::vector<T> &to_vector() & { return items_; }
    const std::vector<T> &to_vector() const & { return items_; }
    std::vector<T> to_vector() && { return std::move(items_); }

    // Apply callback to each element; returns *this for chaining.
    template <class Fn>
    const Collection &each(Fn fn) const {
        for (const auto &item : items_)
            fn(item);
        return *this;
    }
    template <class Fn>
    Collection &each(Fn fn) {
        for (auto &item : items_)
            fn(item);
        return *this;
    }

    // Transform elements; return type is deduced from fn.
    template <class Fn>
    auto map(Fn fn) const -> Collection<decltype(fn(std::declval<const T &>()))> {
        using U = decltype(fn(std::declval<const T &>()));
        std::vector<U> result;
        result.reserve(items_.size());
        for (const auto &item : items_)
            result.push_back(fn(item));
        return Collection<U>(std::move(result));
    }

    // Keep elements for which predicate returns true.
    template <class Fn>
    Collection filter(Fn fn) const {
        std::vector<T> result;
        for (const auto &item : items_)
            if (fn(item))
                result.push_back(item);
        return Collection(std::move(result));
    }

    // Reject elements for which predicate returns true.
    template <class Fn>
    Collection reject(Fn fn) const {
        return filter([&](const T &item) { return !fn(item); });
    }

    // Reduce elements to a single value.
    template <class Acc, class Fn>
    Acc reduce(Acc initial, Fn fn) const {
        Acc acc = std::move(initial);
        for (const auto &item : items_)
            acc = fn(std::move(acc), item);
        return acc;
    }

    // Sum — requires T to support operator+.
    T sum() const {
        if (items_.empty())
            return T{};
        T acc = items_[0];
        for (std::size_t i = 1; i < items_.size(); ++i)
            acc = acc + items_[i];
        return acc;
    }

    // First element (throws if empty).
    T first() const {
        if (items_.empty())
            throw std::out_of_range("Collection::first() called on empty collection");
        return items_.front();
    }
    // First element matching predicate.
    template <class Fn>
    std::optional<T> first(Fn fn) const {
        for (const auto &item : items_)
            if (fn(item))
                return item;
        return std::nullopt;
    }

    // Last element (throws if empty).
    T last() const {
        if (items_.empty())
            throw std::out_of_range("Collection::last() called on empty collection");
        return items_.back();
    }
    // Last element matching predicate.
    template <class Fn>
    std::optional<T> last(Fn fn) const {
        for (auto it = items_.rbegin(); it != items_.rend(); ++it)
            if (fn(*it))
                return *it;
        return std::nullopt;
    }

    // Return true if all elements satisfy predicate.
    template <class Fn>
    bool all(Fn fn) const {
        return std::all_of(items_.begin(), items_.end(), fn);
    }

    // Return true if any element satisfies predicate.
    template <class Fn>
    bool any(Fn fn) const {
        return std::any_of(items_.begin(), items_.end(), fn);
    }

    // Return true if no element satisfies predicate.
    template <class Fn>
    bool none(Fn fn) const {
        return std::none_of(items_.begin(), items_.end(), fn);
    }

    // Extract a field from each element; return type deduced from fn.
    template <class Fn>
    auto pluck(Fn fn) const -> Collection<decltype(fn(std::declval<const T &>()))> {
        return map(fn);
    }

    // Remove duplicate elements (preserves first occurrence order).
    Collection unique() const {
        std::vector<T> result;
        for (const auto &item : items_) {
            if (std::find(result.begin(), result.end(), item) == result.end())
                result.push_back(item);
        }
        return Collection(std::move(result));
    }

    // Sort ascending (requires operator<).
    Collection sort() const {
        std::vector<T> result = items_;
        std::sort(result.begin(), result.end());
        return Collection(std::move(result));
    }

    // Sort with custom comparator.
    template <class Cmp>
    Collection sort(Cmp cmp) const {
        std::vector<T> result = items_;
        std::sort(result.begin(), result.end(), cmp);
        return Collection(std::move(result));
    }

    // Reverse order.
    Collection reverse() const {
        std::vector<T> result(items_.rbegin(), items_.rend());
        return Collection(std::move(result));
    }

    // Take first `n` elements.
    Collection take(std::size_t n) const {
        const auto sz = std::min(n, items_.size());
        return Collection(std::vector<T>(items_.begin(),
                                         items_.begin() + static_cast<std::ptrdiff_t>(sz)));
    }

    // Skip first `n` elements.
    Collection skip(std::size_t n) const {
        if (n >= items_.size())
            return Collection{};
        return Collection(std::vector<T>(items_.begin() + static_cast<std::ptrdiff_t>(n),
                                         items_.end()));
    }

    // Split into chunks of size `n`; last chunk may be smaller.
    Collection<Collection<T>> chunk(std::size_t n) const {
        if (n == 0)
            throw std::invalid_argument("Collection::chunk(): chunk size must be > 0");
        std::vector<Collection<T>> result;
        for (std::size_t i = 0; i < items_.size(); i += n) {
            const auto sz = std::min(i + n, items_.size());
            result.emplace_back(std::vector<T>(
                items_.begin() + static_cast<std::ptrdiff_t>(i),
                items_.begin() + static_cast<std::ptrdiff_t>(sz)));
        }
        return Collection<Collection<T>>(std::move(result));
    }

    // Group by a key function; returns unordered_map<K, Collection<T>>.
    template <class Fn>
    auto group_by(Fn key_fn) const
        -> std::unordered_map<decltype(key_fn(std::declval<const T &>())), Collection<T>> {
        using K = decltype(key_fn(std::declval<const T &>()));
        std::unordered_map<K, std::vector<T>> groups;
        for (const auto &item : items_)
            groups[key_fn(item)].push_back(item);
        std::unordered_map<K, Collection<T>> result;
        for (auto &[k, v] : groups)
            result.emplace(k, Collection<T>(std::move(v)));
        return result;
    }

    // Append element and return *this reference (mutates).
    Collection &push(T item) {
        items_.push_back(std::move(item));
        return *this;
    }

    // Prepend element and return *this reference (mutates).
    Collection &prepend(T item) {
        items_.insert(items_.begin(), std::move(item));
        return *this;
    }

    // Merge another collection into this one (mutates).
    Collection &merge(const Collection &other) {
        items_.insert(items_.end(), other.items_.begin(), other.items_.end());
        return *this;
    }

    // Return concatenation with another collection (non-mutating).
    Collection concat(const Collection &other) const {
        std::vector<T> result = items_;
        result.insert(result.end(), other.items_.begin(), other.items_.end());
        return Collection(std::move(result));
    }

    // Returns true if collection contains the value.
    bool contains(const T &value) const {
        return std::find(items_.begin(), items_.end(), value) != items_.end();
    }

  private:
    std::vector<T> items_;
};

// Convenience factory.
template <class T>
Collection<T> collect(std::vector<T> items) {
    return Collection<T>(std::move(items));
}

template <class T>
Collection<T> collect(std::initializer_list<T> items) {
    return Collection<T>(items);
}

} // namespace caramel
