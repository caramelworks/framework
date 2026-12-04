#pragma once
// caramel/support/helpers.hpp — Global free functions (Laravel-style helpers)
//
// These provide convenient, short-name access to common operations:
//   dd(args...)         — dump values to stderr and terminate
//   dump(args...)       — dump values to stderr and continue
//   env("KEY", "def")   — read environment variable with type coercion
//   now()               — current CarbonTime (UTC)
//   today()             — today at midnight (UTC)
//   tap(value, fn)      — call fn(value) and return value
//   value(v)            — if v is callable, call it; otherwise return as-is

#include <caramel/support/time.hpp>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <type_traits>

namespace caramel {

// ---------------------------------------------------------------------------
// env() — read environment variable with default
// ---------------------------------------------------------------------------
inline std::string env(const char *key, std::string default_val = "") {
    const char *val = std::getenv(key);
    if (!val) return default_val;
    std::string s(val);
    // Type coercion like Laravel: "true"→"1", "false"→"0", "(null)"→""
    if (s == "true")   return "1";
    if (s == "false")  return "0";
    if (s == "null" || s == "(null)" || s == "(empty)") return "";
    return s;
}

inline bool env_bool(const char *key, bool default_val = false) {
    const char *val = std::getenv(key);
    if (!val) return default_val;
    std::string s(val);
    return s == "1" || s == "true" || s == "on" || s == "yes";
}

inline int env_int(const char *key, int default_val = 0) {
    const char *val = std::getenv(key);
    if (!val) return default_val;
    try { return std::stoi(val); }
    catch (...) { return default_val; }
}

// ---------------------------------------------------------------------------
// now() / today() — time helpers
// ---------------------------------------------------------------------------
inline CarbonTime now()   { return CarbonTime::now(); }
inline CarbonTime today() { return CarbonTime::now().start_of_day(); }

// ---------------------------------------------------------------------------
// dump() / dd() — debug helpers
// ---------------------------------------------------------------------------
namespace detail {
template<typename T>
void dump_one(std::ostream &os, const T &v) {
    if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, const char*> ||
                  std::is_same_v<T, std::string_view>) {
        os << '"' << v << '"';
    } else if constexpr (std::is_same_v<T, bool>) {
        os << (v ? "true" : "false");
    } else {
        os << v;
    }
}
} // namespace detail

template<typename... Args>
void dump(const Args &...args) {
    ((detail::dump_one(std::cerr, args), std::cerr << '\n'), ...);
}

template<typename... Args>
[[noreturn]] void dd(const Args &...args) {
    dump(args...);
    std::exit(1);
}

// ---------------------------------------------------------------------------
// tap() — call a function on a value and return the value
// ---------------------------------------------------------------------------
template<typename T, typename F>
T tap(T value, F &&fn) {
    fn(value);
    return value;
}

// ---------------------------------------------------------------------------
// value() — resolve a callable or return the value as-is
// ---------------------------------------------------------------------------
template<typename T>
auto value(T &&v) {
    if constexpr (std::is_invocable_v<T>) {
        return v();
    } else {
        return std::forward<T>(v);
    }
}

} // namespace caramel
