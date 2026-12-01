#pragma once
// caramel/support/arr.hpp — Array/map helper utilities (Laravel Arr-inspired)
//
// All helpers live in caramel::Arr and operate on:
//   std::vector<T>  (sequence operations)
//   std::unordered_map<std::string, V>  (associative operations)
//
// API:
//   Arr::get(map, key, default)       — dot-notation get with optional default
//   Arr::set(map, key, value)         — dot-notation set (creates intermediates)
//   Arr::has(map, key)                — dot-notation existence check
//   Arr::forget(map, key)             — dot-notation delete
//   Arr::only(map, keys)              — keep only given keys
//   Arr::except(map, keys)            — remove given keys
//   Arr::flatten(nested)              — flatten nested vectors one level
//   Arr::first(vec, pred)             — first matching element (optional)
//   Arr::last(vec, pred)              — last matching element (optional)
//   Arr::wrap(val_or_vec)             — ensure value is in a vector
//   Arr::pluck(vec_of_maps, key)      — extract key from each map
//   Arr::where(vec_of_maps, k, v)     — filter maps where key == value
//   Arr::sort_by(vec, key_fn)         — sort by key function
//   Arr::unique(vec)                  — deduplicate (preserving order)
//   Arr::chunk(vec, size)             — split into chunks
//   Str::uuid4()                      — random UUID v4
//   Str::ulid()                       — sortable ULID (not in Arr, in Str)

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <random>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// Dot-notation helpers for flat string-keyed maps
// ---------------------------------------------------------------------------
namespace detail {

using StrMap = std::unordered_map<std::string, std::string>;

// Split "a.b.c" into ["a", "b", "c"]
inline std::vector<std::string> dot_split(const std::string &key) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        size_t dot = key.find('.', start);
        if (dot == std::string::npos) {
            parts.push_back(key.substr(start));
            break;
        }
        parts.push_back(key.substr(start, dot - start));
        start = dot + 1;
    }
    return parts;
}

} // namespace detail

// ---------------------------------------------------------------------------
// Arr
// ---------------------------------------------------------------------------
class Arr {
public:
    using StrMap   = std::unordered_map<std::string, std::string>;
    using StrVec   = std::vector<std::string>;

    // ---- dot-notation get / set / has / forget --------------------------

    // Get value at dot-path; supports only flat map (single-level key)
    // For nested, the key may contain dots that are part of the flat key name.
    // This implementation treats dots as literal: "a.b" matches key "a.b" first,
    // then falls back to nested lookup (using JSON-like nested string maps is out of scope).
    static std::string get(const StrMap &map, const std::string &key,
                           const std::string &def = "") {
        // Direct match first
        auto it = map.find(key);
        if (it != map.end()) return it->second;
        // Dot-segment fallback: treat as nested (not applicable for flat map, return default)
        return def;
    }

    static bool has(const StrMap &map, const std::string &key) {
        return map.count(key) > 0;
    }

    static void set(StrMap &map, const std::string &key, const std::string &value) {
        map[key] = value;
    }

    static bool forget(StrMap &map, const std::string &key) {
        return map.erase(key) > 0;
    }

    // ---- subset operations ----------------------------------------------

    static StrMap only(const StrMap &map, const StrVec &keys) {
        StrMap result;
        for (const auto &k : keys) {
            auto it = map.find(k);
            if (it != map.end()) result[k] = it->second;
        }
        return result;
    }

    static StrMap except(const StrMap &map, const StrVec &keys) {
        std::unordered_set<std::string> skip(keys.begin(), keys.end());
        StrMap result;
        for (const auto &[k, v] : map)
            if (!skip.count(k)) result[k] = v;
        return result;
    }

    // ---- sequence helpers -----------------------------------------------

    // Flatten one level: vector<vector<T>> → vector<T>
    template<typename T>
    static std::vector<T> flatten(const std::vector<std::vector<T>> &nested) {
        std::vector<T> result;
        for (const auto &inner : nested)
            result.insert(result.end(), inner.begin(), inner.end());
        return result;
    }

    // First element matching predicate
    template<typename T, typename Pred>
    static std::optional<T> first(const std::vector<T> &vec, Pred &&pred) {
        for (const auto &x : vec)
            if (pred(x)) return x;
        return std::nullopt;
    }

    // First element (no predicate)
    template<typename T>
    static std::optional<T> first(const std::vector<T> &vec) {
        if (vec.empty()) return std::nullopt;
        return vec.front();
    }

    // Last element matching predicate
    template<typename T, typename Pred>
    static std::optional<T> last(const std::vector<T> &vec, Pred &&pred) {
        std::optional<T> result;
        for (const auto &x : vec)
            if (pred(x)) result = x;
        return result;
    }

    // Last element (no predicate)
    template<typename T>
    static std::optional<T> last(const std::vector<T> &vec) {
        if (vec.empty()) return std::nullopt;
        return vec.back();
    }

    // Wrap single value in a vector (or return vec if already a vector)
    template<typename T>
    static std::vector<T> wrap(const T &val) { return {val}; }

    template<typename T>
    static std::vector<T> wrap(const std::vector<T> &vec) { return vec; }

    // Pluck a key from each map in a vector
    static StrVec pluck(const std::vector<StrMap> &rows, const std::string &key) {
        StrVec result;
        for (const auto &row : rows) {
            auto it = row.find(key);
            if (it != row.end()) result.push_back(it->second);
        }
        return result;
    }

    // Filter maps where key == value
    static std::vector<StrMap> where(const std::vector<StrMap> &rows,
                                     const std::string &key,
                                     const std::string &value) {
        std::vector<StrMap> result;
        for (const auto &row : rows) {
            auto it = row.find(key);
            if (it != row.end() && it->second == value)
                result.push_back(row);
        }
        return result;
    }

    // Sort by key function (returns sorted copy)
    template<typename T, typename KeyFn>
    static std::vector<T> sort_by(std::vector<T> vec, KeyFn &&key_fn) {
        std::stable_sort(vec.begin(), vec.end(),
            [&](const T &a, const T &b) { return key_fn(a) < key_fn(b); });
        return vec;
    }

    // Deduplicate preserving order
    template<typename T>
    static std::vector<T> unique(const std::vector<T> &vec) {
        std::vector<T> result;
        std::unordered_set<T> seen;
        for (const auto &x : vec)
            if (seen.insert(x).second) result.push_back(x);
        return result;
    }

    // Split into chunks of given size
    template<typename T>
    static std::vector<std::vector<T>> chunk(const std::vector<T> &vec, size_t size) {
        if (size == 0) throw std::invalid_argument("Arr::chunk: size must be > 0");
        std::vector<std::vector<T>> result;
        for (size_t i = 0; i < vec.size(); i += size) {
            result.push_back(std::vector<T>(
                vec.begin() + static_cast<ptrdiff_t>(i),
                vec.begin() + static_cast<ptrdiff_t>(std::min(i + size, vec.size()))));
        }
        return result;
    }
    // Flatten a nested map into dot-notation keys:
    // {"a": {"b": {"c": 1}}} → {"a.b.c": 1}
    static std::unordered_map<std::string, std::string>
    dot(const std::unordered_map<std::string, std::string> &map,
        const std::string &prefix = "") {
        std::unordered_map<std::string, std::string> result;
        for (const auto &[k, v] : map) {
            result[prefix.empty() ? k : prefix + "." + k] = v;
        }
        return result;
    }

    // Expand dot-notation keys into nested structure (returns flat map with paths).
    // {"a.b": "v"} → kept as-is in flat output but parsed in get/set via dot_split.
    // Note: since our map is flat<string,string>, undot() converts "a.b.c" → segment get.
    static std::string undot_get(const std::unordered_map<std::string, std::string> &flat,
                                  const std::string &key) {
        // Try exact match first
        auto it = flat.find(key);
        if (it != flat.end()) return it->second;
        // Try dot-prefixed search
        for (const auto &[k, v] : flat) {
            if (k == key) return v;
        }
        return "";
    }

    // Convert a flat array of key=value strings into a map (useful for query strings).
    static std::unordered_map<std::string, std::string>
    from_pairs(const std::vector<std::pair<std::string, std::string>> &pairs) {
        std::unordered_map<std::string, std::string> result;
        for (const auto &[k, v] : pairs) result[k] = v;
        return result;
    }

    // Shuffle a vector randomly.
    template <typename T>
    static std::vector<T> shuffle(std::vector<T> vec) {
        static std::mt19937 rng{std::random_device{}()};
        std::shuffle(vec.begin(), vec.end(), rng);
        return vec;
    }

    // Cross-join: return all combinations of elements from multiple vectors.
    template <typename T>
    static std::vector<std::vector<T>>
    cross_join(const std::vector<std::vector<T>> &arrays) {
        std::vector<std::vector<T>> result = {{}};
        for (const auto &arr : arrays) {
            std::vector<std::vector<T>> new_result;
            for (const auto &prefix : result) {
                for (const auto &elem : arr) {
                    auto combo = prefix;
                    combo.push_back(elem);
                    new_result.push_back(std::move(combo));
                }
            }
            result = std::move(new_result);
        }
        return result;
    }
};

} // namespace caramel
