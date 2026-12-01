#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace caramel {

class ConfigError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Config stores arbitrarily nested key-value data with dot-notation access.
// Values are strings, integers, doubles, booleans, null, arrays or nested maps.
class Config {
  public:
    // Forward declaration of recursive Value type via a wrapper.
    struct Value;
    using Array = std::vector<Value>;
    using Map = std::map<std::string, Value, std::less<>>;
    struct Value {
        std::variant<std::nullptr_t, bool, int64_t, double, std::string, Array, Map> data;
        Value() : data(nullptr) {}
        Value(std::nullptr_t) : data(nullptr) {}
        // bool must come before int64_t to prevent int→int64_t from matching bool overload.
        Value(bool v) : data(v) {}
        Value(int64_t v) : data(v) {}
        Value(double v) : data(v) {}
        Value(std::string v) : data(std::move(v)) {}
        Value(const char *v) : data(std::string(v)) {}
        Value(Array v) : data(std::move(v)) {}
        Value(Map v) : data(std::move(v)) {}
        bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
        bool is_bool() const { return std::holds_alternative<bool>(data); }
        bool is_int() const { return std::holds_alternative<int64_t>(data); }
        bool is_double() const { return std::holds_alternative<double>(data); }
        bool is_string() const { return std::holds_alternative<std::string>(data); }
        bool is_array() const { return std::holds_alternative<Array>(data); }
        bool is_map() const { return std::holds_alternative<Map>(data); }

        bool as_bool(bool default_val = false) const;
        int64_t as_int(int64_t default_val = 0) const;
        double as_double(double default_val = 0.0) const;
        std::string as_string(std::string default_val = "") const;
        const Array &as_array() const;
        const Map &as_map() const;
    };

    Config() = default;

    // Get a value by dot-notation key. Returns the given default if not set.
    Value get(std::string_view key, Value default_val = {}) const;

    // Typed convenience getters.
    std::string string(std::string_view key, std::string default_val = "") const;
    int64_t integer(std::string_view key, int64_t default_val = 0) const;
    double number(std::string_view key, double default_val = 0.0) const;
    bool boolean(std::string_view key, bool default_val = false) const;

    // Set a value by dot-notation key. Intermediate map nodes are created on demand.
    void set(std::string_view key, Value value);

    // Return true if the key exists (the stored value may be null).
    bool has(std::string_view key) const;

    // Load KEY=VALUE pairs from a .env file (skips comments and blank lines).
    void load_env(const std::filesystem::path &path);

    // Parse a JSON object from text and merge its keys under the given prefix.
    // If prefix is empty the JSON root keys are merged at the top level.
    void load_json(std::string_view text, std::string_view prefix = "");

    // Load a JSON config file, using the file stem as the prefix by default.
    void load_file(const std::filesystem::path &path, std::optional<std::string> prefix = {});

    // Serialize the entire config to a compact JSON string.
    std::string to_json() const;

    // Write the serialized config to a file (creates parent directories if needed).
    void save_cache(const std::filesystem::path &path) const;

    // Load an entire config from a cache file previously written by save_cache().
    // Equivalent to load_json(file_contents, "") — merges at the root level.
    void load_cache(const std::filesystem::path &path);

    // Return the root map (top-level keys only).
    const Map &all() const { return root_; }

  private:
    Map root_;
    static Value json_parse(std::string_view text);
    const Value *lookup(std::string_view key) const;
    Value *lookup_or_create(std::string_view key);
};

} // namespace caramel
