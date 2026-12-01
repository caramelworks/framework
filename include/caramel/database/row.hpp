#pragma once
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace caramel::db {

// A single database value (NULL, integer, real, text, or blob).
using Value = std::variant<std::nullptr_t, int64_t, double, std::string, std::vector<uint8_t>>;

inline bool is_null(const Value &v) { return std::holds_alternative<std::nullptr_t>(v); }

inline int64_t as_int(const Value &v) {
    if (auto *p = std::get_if<int64_t>(&v))
        return *p;
    if (auto *p = std::get_if<double>(&v))
        return static_cast<int64_t>(*p);
    if (auto *p = std::get_if<std::string>(&v))
        return std::stoll(*p);
    throw std::bad_variant_access{};
}

inline double as_real(const Value &v) {
    if (auto *p = std::get_if<double>(&v))
        return *p;
    if (auto *p = std::get_if<int64_t>(&v))
        return static_cast<double>(*p);
    if (auto *p = std::get_if<std::string>(&v))
        return std::stod(*p);
    throw std::bad_variant_access{};
}

inline std::string as_text(const Value &v) {
    if (auto *p = std::get_if<std::string>(&v))
        return *p;
    if (auto *p = std::get_if<int64_t>(&v))
        return std::to_string(*p);
    if (auto *p = std::get_if<double>(&v))
        return std::to_string(*p);
    if (std::holds_alternative<std::nullptr_t>(v))
        return "";
    throw std::bad_variant_access{};
}

// A result row: indexed and named column access.
class Row {
  public:
    Row() = default;
    explicit Row(std::vector<std::string> columns, std::vector<Value> values)
        : columns_(std::move(columns)), values_(std::move(values)) {
        for (std::size_t i = 0; i < columns_.size(); ++i)
            index_[columns_[i]] = i;
    }

    std::size_t size() const noexcept { return values_.size(); }

    const Value &operator[](std::size_t i) const { return values_.at(i); }

    const Value &operator[](const std::string &col) const {
        auto it = index_.find(col);
        if (it == index_.end())
            throw std::out_of_range("Column not found: " + col);
        return values_[it->second];
    }

    bool has(const std::string &col) const { return index_.count(col) > 0; }

    const std::vector<std::string> &column_names() const noexcept { return columns_; }

    // Typed accessors.
    bool is_null(const std::string &col) const { return db::is_null((*this)[col]); }
    int64_t integer(const std::string &col) const { return as_int((*this)[col]); }
    double real(const std::string &col) const { return as_real((*this)[col]); }
    std::string text(const std::string &col) const { return as_text((*this)[col]); }

  private:
    std::vector<std::string> columns_;
    std::vector<Value> values_;
    std::unordered_map<std::string, std::size_t> index_;
};

} // namespace caramel::db
