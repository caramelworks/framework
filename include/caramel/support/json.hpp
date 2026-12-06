// caramel/support/json.hpp — lightweight JSON builder, parser, and schema validator
//
// Three layers:
//   1. JsonValue — dynamic JSON tree (null/bool/number/string/array/object)
//   2. JsonSchema — fluent schema builder (type, required, properties, etc.)
//   3. json_parse / json_serialize — round-trip serialization
//
// No external dependencies; requires C++23.
#pragma once
#include <caramel/support/meta.hpp>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace caramel::json {

// ===========================================================================
// JsonValue — dynamic JSON value
// ===========================================================================
class JsonValue;
using JsonArray  = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

class JsonValue {
public:
    using Null    = std::monostate;
    using Storage = std::variant<Null, bool, double, std::string, JsonArray, JsonObject>;

    // Constructors
    JsonValue() = default;                               // null
    JsonValue(std::nullptr_t) : storage_(Null{}) {}
    JsonValue(bool v) : storage_(v) {}
    JsonValue(int v) : storage_(static_cast<double>(v)) {}
    JsonValue(long v) : storage_(static_cast<double>(v)) {}
    JsonValue(long long v) : storage_(static_cast<double>(v)) {}
    JsonValue(double v) : storage_(v) {}
    JsonValue(const char *v) : storage_(std::string(v)) {}
    JsonValue(std::string v) : storage_(std::move(v)) {}
    JsonValue(std::string_view v) : storage_(std::string(v)) {}
    JsonValue(JsonArray v) : storage_(std::move(v)) {}
    JsonValue(JsonObject v) : storage_(std::move(v)) {}
    JsonValue(std::initializer_list<std::pair<const std::string, JsonValue>> il)
        : storage_(JsonObject(il)) {}

    // Type queries
    bool is_null()   const { return std::holds_alternative<Null>(storage_); }
    bool is_bool()   const { return std::holds_alternative<bool>(storage_); }
    bool is_number() const { return std::holds_alternative<double>(storage_); }
    bool is_string() const { return std::holds_alternative<std::string>(storage_); }
    bool is_array()  const { return std::holds_alternative<JsonArray>(storage_); }
    bool is_object() const { return std::holds_alternative<JsonObject>(storage_); }

    // Accessors (throw on wrong type)
    bool as_bool() const {
        if (auto *p = std::get_if<bool>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not a bool");
    }
    double as_number() const {
        if (auto *p = std::get_if<double>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not a number");
    }
    int64_t as_int() const { return static_cast<int64_t>(as_number()); }
    const std::string &as_string() const {
        if (auto *p = std::get_if<std::string>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not a string");
    }
    const JsonArray &as_array() const {
        if (auto *p = std::get_if<JsonArray>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not an array");
    }
    JsonArray &as_array() {
        if (auto *p = std::get_if<JsonArray>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not an array");
    }
    const JsonObject &as_object() const {
        if (auto *p = std::get_if<JsonObject>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not an object");
    }
    JsonObject &as_object() {
        if (auto *p = std::get_if<JsonObject>(&storage_)) return *p;
        throw std::runtime_error("JsonValue: not an object");
    }

    // Object member access
    JsonValue &operator[](const std::string &key) {
        return as_object()[key];
    }
    const JsonValue &operator[](const std::string &key) const {
        const auto &obj = as_object();
        auto it = obj.find(key);
        if (it == obj.end())
            throw std::out_of_range("JsonValue: key not found: " + key);
        return it->second;
    }
    bool has(const std::string &key) const {
        if (!is_object()) return false;
        return as_object().count(key) > 0;
    }
    std::optional<JsonValue> get(const std::string &key) const {
        if (!is_object()) return std::nullopt;
        auto it = as_object().find(key);
        if (it == as_object().end()) return std::nullopt;
        return it->second;
    }

    // Array element access
    JsonValue &operator[](std::size_t i) { return as_array()[i]; }
    const JsonValue &operator[](std::size_t i) const { return as_array()[i]; }
    std::size_t size() const {
        if (is_array())  return as_array().size();
        if (is_object()) return as_object().size();
        return 0;
    }

    Storage &storage() { return storage_; }
    const Storage &storage() const { return storage_; }

private:
    Storage storage_;
};

// ===========================================================================
// json_serialize — JsonValue → string
// ===========================================================================
inline std::string serialize(const JsonValue &v) {
    if (v.is_null())   return "null";
    if (v.is_bool())   return v.as_bool() ? "true" : "false";
    if (v.is_number()) {
        double d = v.as_number();
        if (std::isnan(d) || std::isinf(d)) return "null";
        if (d == std::floor(d) && std::abs(d) < 1e15)
            return std::to_string(static_cast<int64_t>(d));
        return meta::json_encode(d);
    }
    if (v.is_string())
        return meta::json_encode(v.as_string());
    if (v.is_array()) {
        std::string s = "[";
        bool first = true;
        for (const auto &elem : v.as_array()) {
            if (!first) s += ',';
            first = false;
            s += serialize(elem);
        }
        s += ']';
        return s;
    }
    // object
    std::string s = "{";
    bool first = true;
    for (const auto &[k, val] : v.as_object()) {
        if (!first) s += ',';
        first = false;
        s += meta::json_encode(k);
        s += ':';
        s += serialize(val);
    }
    s += '}';
    return s;
}

// ===========================================================================
// json_parse — string → JsonValue (recursive descent)
// ===========================================================================
namespace detail {

struct Parser {
    std::string_view src;
    std::size_t pos = 0;

    char peek() const { return pos < src.size() ? src[pos] : '\0'; }
    char advance() { return src[pos++]; }

    void skip_ws() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' ||
                                     src[pos] == '\n' || src[pos] == '\r'))
            ++pos;
    }

    JsonValue parse_value() {
        skip_ws();
        char c = peek();
        if (c == '"') return parse_string_value();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == 't') { expect("true");  return JsonValue(true); }
        if (c == 'f') { expect("false"); return JsonValue(false); }
        if (c == 'n') { expect("null");  return JsonValue(); }
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        throw std::runtime_error(std::string("Unexpected character: ") + c);
    }

    void expect(std::string_view s) {
        for (char ch : s) {
            if (pos >= src.size() || src[pos] != ch)
                throw std::runtime_error(std::string("Expected '") + std::string(s) + "'");
            ++pos;
        }
    }

    JsonValue parse_number() {
        std::size_t start = pos;
        if (peek() == '-') ++pos;
        while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        if (pos < src.size() && src[pos] == '.') {
            ++pos;
            while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        }
        if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
            ++pos;
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
            while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        }
        double d;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
        auto [ptr, ec] = std::from_chars(src.data() + start, src.data() + pos, d);
        if (ec != std::errc{}) throw std::runtime_error("Invalid number");
#else
        try {
            std::string s(src.data() + start, pos - start);
            std::size_t spos = 0;
            d = std::stod(s, &spos);
            if (spos != s.size()) throw std::runtime_error("Invalid number");
        } catch (const std::invalid_argument&) { throw std::runtime_error("Invalid number"); }
          catch (const std::out_of_range&) { throw std::runtime_error("Invalid number"); }
#endif
        return JsonValue(d);
    }

    std::string parse_string() {
        expect("\"");
        std::string out;
        while (pos < src.size()) {
            char c = advance();
            if (c == '"') return out;
            if (c != '\\') { out += c; continue; }
            if (pos >= src.size()) break;
            char esc = advance();
            switch (esc) {
            case '"':  out += '"';  break;
            case '\\': out += '\\'; break;
            case '/':  out += '/';  break;
            case 'n':  out += '\n'; break;
            case 'r':  out += '\r'; break;
            case 't':  out += '\t'; break;
            case 'b':  out += '\b'; break;
            case 'f':  out += '\f'; break;
            case 'u': {
                if (pos + 4 > src.size()) throw std::runtime_error("Invalid \\u escape");
                unsigned int cp = 0;
                for (int i = 0; i < 4; ++i) {
                    char h = advance();
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= h - '0';
                    else if (h >= 'a' && h <= 'f') cp |= h - 'a' + 10;
                    else if (h >= 'A' && h <= 'F') cp |= h - 'A' + 10;
                    else throw std::runtime_error("Invalid hex digit in \\u escape");
                }
                // Encode as UTF-8
                if (cp < 0x80) { out += static_cast<char>(cp); }
                else if (cp < 0x800) {
                    out += static_cast<char>(0xC0 | (cp >> 6));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                } else {
                    out += static_cast<char>(0xE0 | (cp >> 12));
                    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                }
                break;
            }
            default: throw std::runtime_error(std::string("Invalid escape: \\") + esc);
            }
        }
        throw std::runtime_error("Unterminated string");
    }

    JsonValue parse_string_value() {
        return JsonValue(parse_string());
    }

    JsonValue parse_array() {
        expect("[");
        JsonArray arr;
        skip_ws();
        if (peek() == ']') { advance(); return JsonValue(arr); }
        arr.push_back(parse_value());
        skip_ws();
        while (peek() == ',') {
            advance();
            arr.push_back(parse_value());
            skip_ws();
        }
        expect("]");
        return JsonValue(arr);
    }

    JsonValue parse_object() {
        expect("{");
        JsonObject obj;
        skip_ws();
        if (peek() == '}') { advance(); return JsonValue(obj); }
        auto key = parse_string();
        skip_ws(); expect(":");
        obj[key] = parse_value();
        skip_ws();
        while (peek() == ',') {
            advance();
            skip_ws();
            auto k = parse_string();
            skip_ws(); expect(":");
            obj[k] = parse_value();
            skip_ws();
        }
        expect("}");
        return JsonValue(obj);
    }
};

} // namespace detail

inline JsonValue parse(std::string_view src) {
    detail::Parser p{src};
    auto v = p.parse_value();
    p.skip_ws();
    if (p.pos != src.size())
        throw std::runtime_error("Trailing data after JSON value");
    return v;
}

// ===========================================================================
// JsonSchema — fluent JSON Schema (draft-07 subset) builder + validator
// ===========================================================================
struct ValidationError {
    std::string path;    // JSON Pointer path e.g. "/address/city"
    std::string message;
};

class JsonSchema {
public:
    JsonSchema() = default;
    // Deep copy needed because of unique_ptr<JsonSchema> items_
    JsonSchema(const JsonSchema &o)
        : type_(o.type_), title_(o.title_), description_(o.description_),
          minimum_(o.minimum_), maximum_(o.maximum_),
          min_length_(o.min_length_), max_length_(o.max_length_),
          min_items_(o.min_items_), max_items_(o.max_items_),
          nullable_(o.nullable_), additional_props_(o.additional_props_),
          properties_(o.properties_), required_props_(o.required_props_),
          items_(o.items_ ? std::make_unique<JsonSchema>(*o.items_) : nullptr),
          enum_values_(o.enum_values_) {}
    JsonSchema &operator=(const JsonSchema &o) {
        if (this != &o) *this = JsonSchema(o);
        return *this;
    }
    JsonSchema(JsonSchema &&) = default;
    JsonSchema &operator=(JsonSchema &&) = default;

    // --- Factory helpers ---
    static JsonSchema object()   { JsonSchema s; s.type_ = "object"; return s; }
    static JsonSchema array()    { JsonSchema s; s.type_ = "array";  return s; }
    static JsonSchema string_()  { JsonSchema s; s.type_ = "string"; return s; }
    static JsonSchema number()   { JsonSchema s; s.type_ = "number"; return s; }
    static JsonSchema integer_() { JsonSchema s; s.type_ = "integer"; return s; }
    static JsonSchema boolean()  { JsonSchema s; s.type_ = "boolean"; return s; }
    static JsonSchema null_()    { JsonSchema s; s.type_ = "null";   return s; }
    static JsonSchema any()      { return JsonSchema{}; }

    // --- Fluent builders ---
    JsonSchema &property(std::string name, JsonSchema schema, bool required_ = false) {
        if (required_) required_props_.push_back(name);
        properties_[std::move(name)] = std::move(schema);
        return *this;
    }
    JsonSchema &required(std::vector<std::string> names) {
        required_props_.insert(required_props_.end(), names.begin(), names.end());
        return *this;
    }
    JsonSchema &items(JsonSchema schema) {
        items_ = std::make_unique<JsonSchema>(std::move(schema));
        return *this;
    }
    JsonSchema &min_length(std::size_t n)  { min_length_ = n; return *this; }
    JsonSchema &max_length(std::size_t n)  { max_length_ = n; return *this; }
    JsonSchema &minimum(double n)          { minimum_ = n; return *this; }
    JsonSchema &maximum(double n)          { maximum_ = n; return *this; }
    JsonSchema &min_items(std::size_t n)   { min_items_ = n; return *this; }
    JsonSchema &max_items(std::size_t n)   { max_items_ = n; return *this; }
    JsonSchema &nullable(bool v = true)    { nullable_ = v; return *this; }
    JsonSchema &description(std::string d) { description_ = std::move(d); return *this; }
    JsonSchema &title(std::string t)       { title_ = std::move(t); return *this; }
    JsonSchema &enum_values(std::vector<std::string> vals) {
        enum_values_ = std::move(vals); return *this;
    }
    JsonSchema &additional_properties(bool allow) {
        additional_props_ = allow; return *this;
    }

    // --- Validation ---
    std::vector<ValidationError> validate(const JsonValue &value,
                                          const std::string &path = "") const {
        std::vector<ValidationError> errors;
        validate_impl(value, path, errors);
        return errors;
    }

    bool valid(const JsonValue &value) const {
        return validate(value).empty();
    }

    // --- Schema → JSON representation ---
    JsonValue to_json() const {
        JsonObject obj;
        if (!type_.empty()) {
            if (nullable_ && type_ != "null") {
                // JSON Schema allows array type for nullable
                obj["type"] = JsonValue(JsonArray{JsonValue(type_), JsonValue("null")});
            } else {
                obj["type"] = JsonValue(type_);
            }
        }
        if (!title_.empty())       obj["title"]       = JsonValue(title_);
        if (!description_.empty()) obj["description"] = JsonValue(description_);
        if (minimum_)              obj["minimum"]     = JsonValue(*minimum_);
        if (maximum_)              obj["maximum"]     = JsonValue(*maximum_);
        if (min_length_)           obj["minLength"]   = JsonValue((double)*min_length_);
        if (max_length_)           obj["maxLength"]   = JsonValue((double)*max_length_);
        if (min_items_)            obj["minItems"]    = JsonValue((double)*min_items_);
        if (max_items_)            obj["maxItems"]    = JsonValue((double)*max_items_);
        if (!enum_values_.empty()) {
            JsonArray ea;
            for (const auto &e : enum_values_) ea.push_back(JsonValue(e));
            obj["enum"] = JsonValue(ea);
        }
        if (!properties_.empty()) {
            JsonObject props;
            for (const auto &[k, v] : properties_)
                props[k] = v.to_json();
            obj["properties"] = JsonValue(props);
        }
        if (!required_props_.empty()) {
            JsonArray req;
            for (const auto &r : required_props_) req.push_back(JsonValue(r));
            obj["required"] = JsonValue(req);
        }
        if (!additional_props_) {
            obj["additionalProperties"] = JsonValue(false);
        }
        if (items_)
            obj["items"] = items_->to_json();
        return JsonValue(obj);
    }

private:
    std::string type_;
    std::string title_;
    std::string description_;
    std::optional<double> minimum_;
    std::optional<double> maximum_;
    std::optional<std::size_t> min_length_;
    std::optional<std::size_t> max_length_;
    std::optional<std::size_t> min_items_;
    std::optional<std::size_t> max_items_;
    bool nullable_         = false;
    bool additional_props_ = true;
    std::map<std::string, JsonSchema> properties_;
    std::vector<std::string> required_props_;
    std::unique_ptr<JsonSchema> items_;
    std::vector<std::string> enum_values_;

    void validate_impl(const JsonValue &v,
                       const std::string &path,
                       std::vector<ValidationError> &errors) const {
        // Null handling
        if (v.is_null()) {
            if (!type_.empty() && type_ != "null" && !nullable_)
                errors.push_back({path, "Expected " + type_ + " but got null"});
            return;
        }

        // Type check (also enforce null schema on non-null values)
        if (type_ == "null") {
            errors.push_back({path, "Expected null"});
            return;
        }
        if (!type_.empty()) {
            bool ok = false;
            if      (type_ == "string")  ok = v.is_string();
            else if (type_ == "number")  ok = v.is_number();
            else if (type_ == "integer") ok = v.is_number() && (v.as_number() == std::floor(v.as_number()));
            else if (type_ == "boolean") ok = v.is_bool();
            else if (type_ == "array")   ok = v.is_array();
            else if (type_ == "object")  ok = v.is_object();
            if (!ok) errors.push_back({path, "Expected type '" + type_ + "'"});
        }

        // String constraints
        if (v.is_string()) {
            const auto &s = v.as_string();
            if (min_length_ && s.size() < *min_length_)
                errors.push_back({path, "String too short (min " + std::to_string(*min_length_) + ")"});
            if (max_length_ && s.size() > *max_length_)
                errors.push_back({path, "String too long (max " + std::to_string(*max_length_) + ")"});
            if (!enum_values_.empty()) {
                bool found = false;
                for (const auto &e : enum_values_) if (e == s) { found = true; break; }
                if (!found) errors.push_back({path, "Value not in enum"});
            }
        }

        // Number constraints
        if (v.is_number()) {
            double d = v.as_number();
            if (minimum_ && d < *minimum_)
                errors.push_back({path, "Number below minimum " + meta::json_encode(*minimum_)});
            if (maximum_ && d > *maximum_)
                errors.push_back({path, "Number above maximum " + meta::json_encode(*maximum_)});
        }

        // Array constraints
        if (v.is_array()) {
            const auto &arr = v.as_array();
            if (min_items_ && arr.size() < *min_items_)
                errors.push_back({path, "Array too short"});
            if (max_items_ && arr.size() > *max_items_)
                errors.push_back({path, "Array too long"});
            if (items_) {
                for (std::size_t i = 0; i < arr.size(); ++i)
                    items_->validate_impl(arr[i], path + "/" + std::to_string(i), errors);
            }
        }

        // Object constraints
        if (v.is_object()) {
            const auto &obj = v.as_object();
            // Required properties
            for (const auto &req : required_props_) {
                if (!obj.count(req))
                    errors.push_back({path + "/" + req, "Required property missing"});
            }
            // Property schemas
            for (const auto &[k, schema] : properties_) {
                auto it = obj.find(k);
                if (it != obj.end())
                    schema.validate_impl(it->second, path + "/" + k, errors);
            }
            // Additional properties
            if (!additional_props_) {
                for (const auto &[k, _] : obj) {
                    if (!properties_.count(k))
                        errors.push_back({path + "/" + k, "Additional property not allowed"});
                }
            }
        }
    }
};

} // namespace caramel::json
