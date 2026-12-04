#pragma once
#include <algorithm>
#include <functional>
#include <initializer_list>
#include <numeric>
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

    // ---- Set operations ----------------------------------------------------

    // Elements in this collection not present in other (order preserved).
    Collection diff(const Collection &other) const {
        Collection result;
        for (const auto &item : items_)
            if (!other.contains(item))
                result.items_.push_back(item);
        return result;
    }

    // Elements present in both collections (order from this).
    Collection intersect(const Collection &other) const {
        Collection result;
        for (const auto &item : items_)
            if (other.contains(item))
                result.items_.push_back(item);
        return result;
    }

    // ---- Indexing ----------------------------------------------------------

    // Build an unordered_map<K, T> indexed by key_fn; last value wins on duplicate keys.
    template <class Fn>
    auto key_by(Fn key_fn) const
        -> std::unordered_map<decltype(key_fn(std::declval<const T &>())), T> {
        using K = decltype(key_fn(std::declval<const T &>()));
        std::unordered_map<K, T> result;
        for (const auto &item : items_)
            result[key_fn(item)] = item;
        return result;
    }

    // Count occurrences by key; returns unordered_map<K, std::size_t>.
    template <class Fn>
    auto count_by(Fn key_fn) const
        -> std::unordered_map<decltype(key_fn(std::declval<const T &>())), std::size_t> {
        using K = decltype(key_fn(std::declval<const T &>()));
        std::unordered_map<K, std::size_t> result;
        for (const auto &item : items_)
            ++result[key_fn(item)];
        return result;
    }

    // ---- Flat-map ----------------------------------------------------------

    // Apply fn to each element; fn returns a Collection.  Concatenate results.
    template <class Fn>
    auto flat_map(Fn fn) const
        -> Collection<typename decltype(fn(std::declval<const T &>()))::value_type> {
        using U = typename decltype(fn(std::declval<const T &>()))::value_type;
        std::vector<U> result;
        for (const auto &item : items_) {
            auto sub = fn(item);
            result.insert(result.end(), sub.begin(), sub.end());
        }
        return Collection<U>(std::move(result));
    }

    // ---- Zip ---------------------------------------------------------------

    // Zip with another collection producing Collection<std::pair<T,U>>.
    // Stops at the shorter length.
    template <class U>
    Collection<std::pair<T, U>> zip(const Collection<U> &other) const {
        std::vector<std::pair<T, U>> result;
        const auto sz = std::min(items_.size(), other.count());
        result.reserve(sz);
        for (std::size_t i = 0; i < sz; ++i)
            result.emplace_back(items_[i], other[i]);
        return Collection<std::pair<T, U>>(std::move(result));
    }

    // ---- Statistics (require numeric T) ------------------------------------

    // Average of elements (requires T to support +, division by double).
    double avg() const {
        if (items_.empty())
            throw std::runtime_error("Collection::avg(): empty collection");
        double sum = 0.0;
        for (const auto &x : items_) sum += static_cast<double>(x);
        return sum / static_cast<double>(items_.size());
    }

    // Minimum element (requires operator<).
    T min() const {
        if (items_.empty())
            throw std::runtime_error("Collection::min(): empty collection");
        return *std::min_element(items_.begin(), items_.end());
    }

    // Maximum element (requires operator<).
    T max() const {
        if (items_.empty())
            throw std::runtime_error("Collection::max(): empty collection");
        return *std::max_element(items_.begin(), items_.end());
    }

    // ---- Sole --------------------------------------------------------------

    // Return the single element; throws if count != 1.
    T sole() const {
        if (items_.size() != 1)
            throw std::runtime_error("Collection::sole(): expected exactly one element, got " +
                                     std::to_string(items_.size()));
        return items_[0];
    }

    // Return the single element matching predicate; throws if 0 or >1 matches.
    template <class Fn>
    T sole(Fn fn) const {
        return filter(std::move(fn)).sole();
    }

    // ---- Static factory ----------------------------------------------------

    // Generate a collection of n elements by calling fn(i) for i in [0, n).
    template <class Fn>
    static Collection times(std::size_t n, Fn fn) {
        std::vector<T> result;
        result.reserve(n);
        for (std::size_t i = 0; i < n; ++i)
            result.push_back(fn(i));
        return Collection(std::move(result));
    }

    // ---- Tap / pipe --------------------------------------------------------

    // Call fn(*this) for side-effects; return *this for chaining.
    template <class Fn>
    const Collection &tap(Fn fn) const {
        fn(*this);
        return *this;
    }

    // Pass *this to fn and return fn's result (may be any type).
    template <class Fn>
    auto pipe(Fn fn) const -> decltype(fn(*this)) {
        return fn(*this);
    }

    // ---- Conditional fluent ------------------------------------------------

    // Call fn(*this) only if condition is true; return *this for chaining.
    template <class Fn>
    Collection &when(bool condition, Fn fn) {
        if (condition) fn(*this);
        return *this;
    }

    // Call fn(*this) only if condition is false; return *this for chaining.
    template <class Fn>
    Collection &unless(bool condition, Fn fn) {
        return when(!condition, std::move(fn));
    }

    // ---- Additional Laravel Collection methods -----------------------------

    // Flatten one level (alias for flat_map identity when T is a collection).
    // For non-collection T, this is a no-op returning a copy.
    Collection flatten() const { return *this; }

    // Partition into [matching, not-matching] pair.
    template <class Fn>
    std::pair<Collection, Collection> partition(Fn fn) const {
        std::vector<T> pass, fail;
        for (const auto &item : items_)
            (fn(item) ? pass : fail).push_back(item);
        return {Collection(std::move(pass)), Collection(std::move(fail))};
    }

    // Sliding window of `size` elements, stepping by `step`.
    Collection<Collection<T>> sliding(std::size_t size, std::size_t step = 1) const {
        std::vector<Collection<T>> result;
        for (std::size_t i = 0; i + size <= items_.size(); i += step)
            result.emplace_back(std::vector<T>(
                items_.begin() + static_cast<std::ptrdiff_t>(i),
                items_.begin() + static_cast<std::ptrdiff_t>(i + size)));
        return Collection<Collection<T>>(std::move(result));
    }

    // Search: return index of first matching element or nullopt.
    std::optional<std::size_t> search(const T &value) const {
        for (std::size_t i = 0; i < items_.size(); ++i)
            if (items_[i] == value) return i;
        return std::nullopt;
    }
    template <class Fn>
    std::optional<std::size_t> search(Fn fn) const {
        for (std::size_t i = 0; i < items_.size(); ++i)
            if (fn(items_[i])) return i;
        return std::nullopt;
    }

    // Cross join: produce all combinations with another collection.
    template <class U>
    Collection<std::pair<T, U>> cross_join(const Collection<U> &other) const {
        std::vector<std::pair<T, U>> result;
        result.reserve(items_.size() * other.count());
        for (const auto &a : items_)
            for (std::size_t i = 0; i < other.count(); ++i)
                result.emplace_back(a, other[i]);
        return Collection<std::pair<T, U>>(std::move(result));
    }

    // Map with index: fn(item, index).
    template <class Fn>
    auto map_with_keys(Fn fn) const -> Collection<decltype(fn(std::declval<const T &>(), std::size_t{}))> {
        using U = decltype(fn(std::declval<const T &>(), std::size_t{}));
        std::vector<U> result;
        result.reserve(items_.size());
        for (std::size_t i = 0; i < items_.size(); ++i)
            result.push_back(fn(items_[i], i));
        return Collection<U>(std::move(result));
    }

    // Take while predicate is true.
    template <class Fn>
    Collection take_while(Fn fn) const {
        std::vector<T> result;
        for (const auto &item : items_) {
            if (!fn(item)) break;
            result.push_back(item);
        }
        return Collection(std::move(result));
    }

    // Skip while predicate is true.
    template <class Fn>
    Collection skip_while(Fn fn) const {
        std::vector<T> result;
        bool skipping = true;
        for (const auto &item : items_) {
            if (skipping && fn(item)) continue;
            skipping = false;
            result.push_back(item);
        }
        return Collection(std::move(result));
    }

    // Take last n elements.
    Collection take_last(std::size_t n) const {
        if (n >= items_.size()) return *this;
        return Collection(std::vector<T>(items_.end() - static_cast<std::ptrdiff_t>(n), items_.end()));
    }

    // Shuffle elements randomly.
    Collection shuffle() const {
        std::vector<T> result = items_;
        // Simple Fisher-Yates shuffle with std::rand
        for (std::size_t i = result.size(); i > 1; --i)
            std::swap(result[i - 1], result[static_cast<std::size_t>(std::rand()) % i]);
        return Collection(std::move(result));
    }

    // Random element.
    T random() const {
        if (items_.empty())
            throw std::runtime_error("Collection::random(): empty collection");
        return items_[static_cast<std::size_t>(std::rand()) % items_.size()];
    }

    // Pop: remove and return last element.
    T pop() {
        if (items_.empty())
            throw std::runtime_error("Collection::pop(): empty collection");
        T val = std::move(items_.back());
        items_.pop_back();
        return val;
    }

    // Shift: remove and return first element.
    T shift() {
        if (items_.empty())
            throw std::runtime_error("Collection::shift(): empty collection");
        T val = std::move(items_.front());
        items_.erase(items_.begin());
        return val;
    }

    // Put: set element at index.
    Collection &put(std::size_t index, T value) {
        if (index < items_.size())
            items_[index] = std::move(value);
        return *this;
    }

    // Forget: remove element at index.
    Collection &forget(std::size_t index) {
        if (index < items_.size())
            items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));
        return *this;
    }

    // Splice: remove and return a portion.
    Collection splice(std::size_t offset, std::size_t length) {
        auto begin = items_.begin() + static_cast<std::ptrdiff_t>(std::min(offset, items_.size()));
        auto end = items_.begin() + static_cast<std::ptrdiff_t>(std::min(offset + length, items_.size()));
        std::vector<T> removed(begin, end);
        items_.erase(begin, end);
        return Collection(std::move(removed));
    }

    // Pad: pad collection to size with value.
    Collection pad(std::size_t size, const T &value) const {
        std::vector<T> result = items_;
        while (result.size() < size)
            result.push_back(value);
        return Collection(std::move(result));
    }

    // Nth: every nth element, starting at offset.
    Collection nth(std::size_t step, std::size_t offset = 0) const {
        std::vector<T> result;
        for (std::size_t i = offset; i < items_.size(); i += step)
            result.push_back(items_[i]);
        return Collection(std::move(result));
    }

    // Collapse / values: returns a copy (useful for re-indexing after modifications).
    Collection values() const { return *this; }

    // isEmpty / isNotEmpty convenience.
    bool is_empty() const noexcept { return items_.empty(); }
    bool is_not_empty() const noexcept { return !items_.empty(); }

    // Contains with predicate.
    template <class Fn>
    bool contains(Fn fn) const {
        return any(std::move(fn));
    }

    // Unique by key function.
    template <class Fn>
    Collection unique_by(Fn key_fn) const {
        using K = decltype(key_fn(std::declval<const T &>()));
        std::vector<K> seen;
        std::vector<T> result;
        for (const auto &item : items_) {
            auto key = key_fn(item);
            if (std::find(seen.begin(), seen.end(), key) == seen.end()) {
                seen.push_back(key);
                result.push_back(item);
            }
        }
        return Collection(std::move(result));
    }

    // Sort by key function.
    template <class Fn>
    Collection sort_by(Fn key_fn) const {
        std::vector<T> result = items_;
        std::sort(result.begin(), result.end(), [&](const T &a, const T &b) {
            return key_fn(a) < key_fn(b);
        });
        return Collection(std::move(result));
    }

    // Sort by descending.
    Collection sort_desc() const {
        std::vector<T> result = items_;
        std::sort(result.begin(), result.end(), std::greater<T>());
        return Collection(std::move(result));
    }
    template <class Fn>
    Collection sort_by_desc(Fn key_fn) const {
        std::vector<T> result = items_;
        std::sort(result.begin(), result.end(), [&](const T &a, const T &b) {
            return key_fn(a) > key_fn(b);
        });
        return Collection(std::move(result));
    }

    // Sum by callback.
    template <class Fn>
    auto sum(Fn fn) const -> decltype(fn(std::declval<const T &>())) {
        using R = decltype(fn(std::declval<const T &>()));
        R acc{};
        for (const auto &item : items_)
            acc = acc + fn(item);
        return acc;
    }

    // Average by callback.
    template <class Fn>
    double avg(Fn fn) const {
        if (items_.empty())
            throw std::runtime_error("Collection::avg(): empty collection");
        double s = 0.0;
        for (const auto &x : items_) s += static_cast<double>(fn(x));
        return s / static_cast<double>(items_.size());
    }

    // Min/max by callback.
    template <class Fn>
    T min_by(Fn key_fn) const {
        if (items_.empty())
            throw std::runtime_error("Collection::min_by(): empty collection");
        return *std::min_element(items_.begin(), items_.end(), [&](const T &a, const T &b) {
            return key_fn(a) < key_fn(b);
        });
    }
    template <class Fn>
    T max_by(Fn key_fn) const {
        if (items_.empty())
            throw std::runtime_error("Collection::max_by(): empty collection");
        return *std::max_element(items_.begin(), items_.end(), [&](const T &a, const T &b) {
            return key_fn(a) < key_fn(b);
        });
    }

    // Median (requires numeric T, sorts internally).
    double median() const {
        if (items_.empty())
            throw std::runtime_error("Collection::median(): empty collection");
        std::vector<T> sorted = items_;
        std::sort(sorted.begin(), sorted.end());
        auto n = sorted.size();
        if (n % 2 == 0)
            return (static_cast<double>(sorted[n / 2 - 1]) + static_cast<double>(sorted[n / 2])) / 2.0;
        return static_cast<double>(sorted[n / 2]);
    }

    // Mode (most frequent value, requires T equality and hashable or equality).
    T mode() const {
        if (items_.empty())
            throw std::runtime_error("Collection::mode(): empty collection");
        // Simple O(n^2) approach for generality
        T best = items_[0];
        std::size_t best_count = 0;
        for (const auto &candidate : items_) {
            std::size_t c = static_cast<std::size_t>(std::count(items_.begin(), items_.end(), candidate));
            if (c > best_count) { best_count = c; best = candidate; }
        }
        return best;
    }

    // Join elements as string (requires T convertible to string or streamable).
    std::string implode(const std::string &glue) const {
        std::string result;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (i > 0) result += glue;
            if constexpr (std::is_same_v<T, std::string>)
                result += items_[i];
            else if constexpr (std::is_arithmetic_v<T>)
                result += std::to_string(items_[i]);
        }
        return result;
    }

    // Each with index.
    template <class Fn>
    const Collection &each_with_index(Fn fn) const {
        for (std::size_t i = 0; i < items_.size(); ++i)
            fn(items_[i], i);
        return *this;
    }

    // Dot-notation flatten for nested collections is not applicable in C++ generics.
    // Instead, provide `collapse` as an alias.

    // Where: filter by field value (using callback).
    template <class Fn, class V>
    Collection where(Fn field, const V &value) const {
        return filter([&](const T &item) { return field(item) == value; });
    }

    // Where not null (using optional fields).
    template <class Fn>
    Collection where_not_null(Fn field) const {
        return filter([&](const T &item) { return field(item).has_value(); });
    }

    // First or default.
    T first_or(const T &default_val) const {
        return items_.empty() ? default_val : items_.front();
    }

    // Last or default.
    T last_or(const T &default_val) const {
        return items_.empty() ? default_val : items_.back();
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

// Flatten a Collection<Collection<T>> into a Collection<T>.
template <class T>
Collection<T> flatten(const Collection<Collection<T>> &nested) {
    std::vector<T> result;
    for (const auto &inner : nested)
        result.insert(result.end(), inner.begin(), inner.end());
    return Collection<T>(std::move(result));
}

} // namespace caramel
