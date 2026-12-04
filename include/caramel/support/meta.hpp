// caramel/support/meta.hpp — compile-time type/callable metadata utilities
//
// Provides C++ equivalents of PHP's reflection system:
//   - TypeName<T>: compile-time type name string
//   - FunctionTraits<F>: return type, argument types, arity
//   - ColumnDescriptor + columns(...): typed model attribute declarations
//   - toArray / toJson helpers for Model serialization
//
// No external dependencies; requires C++23.
#pragma once
#include <array>
#include <cstring>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace caramel::meta {

// ---------------------------------------------------------------------------
// type_name<T>() — readable, demangled-style type name string
// Uses __PRETTY_FUNCTION__ on GCC/Clang; falls back to typeid.
// ---------------------------------------------------------------------------
namespace detail {
template <class T>
constexpr std::string_view raw_type_name() {
#if defined(__GNUC__) || defined(__clang__)
    constexpr std::string_view pf = __PRETTY_FUNCTION__;
    // GCC:   "constexpr std::string_view caramel::meta::detail::raw_type_name() [with T = int]"
    // Clang: "std::string_view caramel::meta::detail::raw_type_name() [T = int]"
    constexpr auto prefix_gcc   = std::string_view("with T = ");
    constexpr auto prefix_clang = std::string_view("T = ");
    auto start = pf.find(prefix_gcc);
    std::string_view prefix = prefix_gcc;
    if (start == std::string_view::npos) {
        start = pf.find(prefix_clang);
        prefix = prefix_clang;
    }
    if (start == std::string_view::npos) return pf;
    start += prefix.size();
    auto end = pf.rfind(']');
    if (end == std::string_view::npos) return pf.substr(start);
    return pf.substr(start, end - start);
#else
    return typeid(T).name();
#endif
}
} // namespace detail

// Returns a human-readable type name string at compile time.
template <class T>
constexpr std::string_view type_name() {
    return detail::raw_type_name<T>();
}

// ---------------------------------------------------------------------------
// FunctionTraits<F> — arity, return type, argument types
// Works for plain functions, member functions, lambdas and std::function.
// ---------------------------------------------------------------------------
template <class F, class = void>
struct FunctionTraits;

// Plain function pointer
template <class R, class... Args>
struct FunctionTraits<R(Args...)> {
    using return_type = R;
    using args = std::tuple<Args...>;
    static constexpr std::size_t arity = sizeof...(Args);
    template <std::size_t I>
    using arg = std::tuple_element_t<I, args>;
};

// Function pointer type
template <class R, class... Args>
struct FunctionTraits<R(*)(Args...)> : FunctionTraits<R(Args...)> {};

// const member function
template <class C, class R, class... Args>
struct FunctionTraits<R(C::*)(Args...) const> : FunctionTraits<R(Args...)> {};

// non-const member function
template <class C, class R, class... Args>
struct FunctionTraits<R(C::*)(Args...)> : FunctionTraits<R(Args...)> {};

// Lambda / callable: resolve via operator()
template <class F>
struct FunctionTraits<F, std::void_t<decltype(&F::operator())>>
    : FunctionTraits<decltype(&F::operator())> {};

// ---------------------------------------------------------------------------
// ColumnDescriptor — typed column declaration for Model<Derived>
// ---------------------------------------------------------------------------
template <class T>
struct ColumnDescriptor {
    std::string_view name;
    using value_type = T;
};

template <class T>
constexpr ColumnDescriptor<T> column(std::string_view name) {
    return ColumnDescriptor<T>{name};
}

// columns(...) packs descriptors into a tuple for iteration
template <class... Ds>
constexpr auto columns(Ds... ds) {
    return std::tuple<Ds...>{ds...};
}

// ---------------------------------------------------------------------------
// has_columns<M> — detects whether M declares a 'columns' constexpr member
// ---------------------------------------------------------------------------
template <class M, class = void>
inline constexpr bool has_columns = false;

template <class M>
inline constexpr bool has_columns<M, std::void_t<decltype(M::columns)>> = true;

// ---------------------------------------------------------------------------
// column_names<M>() — returns vector of column name strings for a model
// that declares 'static constexpr auto columns = meta::columns(...)'.
// Falls back to empty vector for models without column declarations.
// ---------------------------------------------------------------------------
namespace detail {
template <class Tuple, std::size_t... Is>
std::vector<std::string> col_names_impl(const Tuple &t, std::index_sequence<Is...>) {
    return {std::string(std::get<Is>(t).name)...};
}
} // namespace detail

template <class M>
std::vector<std::string> column_names() {
    if constexpr (has_columns<M>) {
        constexpr auto &cols = M::columns;
        return detail::col_names_impl(
            cols, std::make_index_sequence<std::tuple_size_v<std::decay_t<decltype(cols)>>>{});
    }
    return {};
}

// ---------------------------------------------------------------------------
// json_encode — minimal JSON value serializer for db::Value-compatible types
// ---------------------------------------------------------------------------
inline std::string json_encode(std::nullptr_t) { return "null"; }
inline std::string json_encode(bool v) { return v ? "true" : "false"; }
inline std::string json_encode(int64_t v) { return std::to_string(v); }
inline std::string json_encode(double v) {
    // Avoid trailing zeros and scientific notation for typical database values.
    std::string s = std::to_string(v);
    auto dot = s.find('.');
    if (dot != std::string::npos) {
        auto last = s.find_last_not_of('0');
        if (last == dot) ++last;
        s.erase(last + 1);
    }
    return s;
}
inline std::string json_encode(const std::string &v) {
    std::string out;
    out.reserve(v.size() + 2);
    out += '"';
    for (unsigned char c : v) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                char buf[7];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    out += '"';
    return out;
}

// ---------------------------------------------------------------------------
// ClassInfo — static metadata for a model class
// Returned by reflect<M>().
// ---------------------------------------------------------------------------
template <class M>
struct ClassInfo {
    std::string_view class_name;
    std::vector<std::string> col_names;

    bool has_column(std::string_view name) const {
        for (const auto &n : col_names)
            if (n == name) return true;
        return false;
    }
};

template <class M>
ClassInfo<M> reflect() {
    return ClassInfo<M>{type_name<M>(), ::caramel::meta::column_names<M>()};
}

} // namespace caramel::meta

// ---------------------------------------------------------------------------
// Global helpers — caramel:: namespace
// ---------------------------------------------------------------------------
namespace caramel {

// tap(value, fn) — invoke fn(value) and return value unchanged.
// Mirrors Laravel's tap() global helper: useful for fluent side-effects.
//   auto user = tap(User::create(conn, attrs), [](User &u) {
//       Log::info("User created: " + u.email());
//   });
template<typename T, typename F>
T tap(T value, F fn) {
    fn(value);
    return value;
}

// value(fn) — invoke fn() and return its result. Useful to convert a
// callable to its return value inside an expression.
template<typename F>
auto value(F fn) -> decltype(fn()) {
    return fn();
}

} // namespace caramel
