#pragma once
// caramel/validation/validator.hpp — Laravel-like declarative validation
//
// Rules supported (all as std::string rule definitions):
//   required          — field must be present and non-empty
//   nullable          — allow null/empty; don't fail required implicitly
//   string            — must be a string (all input is strings, so: non-empty check only)
//   numeric           — parseable as double
//   integer           — parseable as int64
//   boolean           — "true"/"false"/"1"/"0"/"yes"/"no"
//   min:N             — numeric >= N; string len >= N
//   max:N             — numeric <= N; string len <= N
//   min_digits:N      — integer >= N digits
//   max_digits:N      — integer <= N digits
//   between:N,M       — min:N and max:M
//   size:N            — numeric == N or string len == N
//   email             — basic email format check
//   url               — starts with http:// or https://
//   alpha             — only [a-zA-Z]
//   alpha_num         — only [a-zA-Z0-9]
//   alpha_dash        — only [a-zA-Z0-9_-]
//   starts_with:X     — string starts with X (or comma list: any of them)
//   ends_with:X       — string ends with X (or comma list: any of them)
//   in:a,b,c          — value is one of a,b,c
//   not_in:a,b,c      — value is not any of a,b,c
//   confirmed         — field_confirmation key must equal field value
//   same:other        — value equals field "other"
//   different:other   — value differs from field "other"
//   regex:pattern     — value matches ECMAScript regex
//   present           — key must exist (even if empty)
//   filled            — if present, must be non-empty
//
// Usage:
//   auto [ok, errors] = Validator::make(input, {
//       {"name",  {"required", "string", "max:100"}},
//       {"email", {"required", "email"}},
//       {"age",   {"required", "integer", "min:18"}},
//   }).validate();

#include <cstdint>
#include <functional>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// ValidationError — bag of field → [messages]
// ---------------------------------------------------------------------------
class ValidationErrors {
public:
    void add(const std::string &field, std::string message) {
        errors_[field].push_back(std::move(message));
    }

    bool has(const std::string &field) const {
        return errors_.count(field) > 0 && !errors_.at(field).empty();
    }

    const std::vector<std::string> &get(const std::string &field) const {
        static const std::vector<std::string> empty;
        auto it = errors_.find(field);
        return it == errors_.end() ? empty : it->second;
    }

    std::string first(const std::string &field) const {
        const auto &msgs = get(field);
        return msgs.empty() ? "" : msgs.front();
    }

    bool empty() const { return errors_.empty(); }
    bool any()   const { return !errors_.empty(); }
    std::size_t count() const { return errors_.size(); }

    const std::unordered_map<std::string, std::vector<std::string>> &all() const {
        return errors_;
    }

private:
    std::unordered_map<std::string, std::vector<std::string>> errors_;
};

class ValidationException : public std::runtime_error {
public:
    explicit ValidationException(ValidationErrors e)
        : std::runtime_error("Validation failed"), errors_(std::move(e)) {}
    const ValidationErrors &errors() const { return errors_; }
private:
    ValidationErrors errors_;
};

// ---------------------------------------------------------------------------
// Validator
// ---------------------------------------------------------------------------
class Validator {
public:
    using Input   = std::unordered_map<std::string, std::string>;
    using Rules   = std::unordered_map<std::string, std::vector<std::string>>;
    using Messages= std::unordered_map<std::string, std::string>;  // "field.rule" → msg

    struct Result {
        bool             passes;
        ValidationErrors errors;
    };

    // ---- factory ----------------------------------------------------------
    static Validator make(const Input &input, const Rules &rules,
                          Messages custom_messages = {}) {
        return Validator{input, rules, std::move(custom_messages)};
    }

    // ---- run validation ---------------------------------------------------
    Result validate() {
        for (const auto &[field, rule_list] : rules_) {
            validate_field(field, rule_list);
        }
        return {errors_.empty(), std::move(errors_)};
    }

    // Validate and throw on failure
    Input validated() {
        auto result = validate();
        if (!result.passes)
            throw ValidationException(std::move(result.errors));
        // Return only the keys declared in rules_
        Input out;
        for (const auto &[field, _] : rules_) {
            auto it = input_.find(field);
            if (it != input_.end()) out[field] = it->second;
        }
        return out;
    }

    bool passes()  { return validate().passes; }
    bool fails()   { return !passes(); }

private:
    Validator(const Input &input, const Rules &rules, Messages msgs)
        : input_(input), rules_(rules), custom_messages_(std::move(msgs)) {}

    // ---- per-field validation ---------------------------------------------
    void validate_field(const std::string &field, const std::vector<std::string> &rules) {
        bool is_nullable   = contains(rules, "nullable");
        bool is_required   = contains(rules, "required");
        bool is_present    = contains(rules, "present");
        bool is_filled     = contains(rules, "filled");
        bool field_present = input_.count(field) > 0;
        bool field_empty   = !field_present || input_.at(field).empty();

        // present rule
        if (is_present && !field_present) {
            add_error(field, "present", "The " + field + " field must be present.");
            return;
        }

        // required rule
        if (is_required && field_empty) {
            add_error(field, "required", "The " + field + " field is required.");
            return;
        }

        // filled (present but non-empty)
        if (is_filled && field_present && field_empty) {
            add_error(field, "filled", "The " + field + " field must not be empty when present.");
            return;
        }

        // Skip remaining rules when field absent or empty+nullable
        if (!field_present) return;
        const std::string &value = input_.at(field);
        if (value.empty() && is_nullable) return;

        // Run other rules
        for (const std::string &rule : rules) {
            if (rule == "required" || rule == "nullable" ||
                rule == "present"  || rule == "filled") continue;
            apply_rule(field, value, rule);
        }
    }

    // ---- rule application -------------------------------------------------
    void apply_rule(const std::string &field, const std::string &value,
                    const std::string &rule) {
        // Split "rule_name:params"
        auto colon = rule.find(':');
        std::string name   = (colon == std::string::npos) ? rule : rule.substr(0, colon);
        std::string params = (colon == std::string::npos) ? "" : rule.substr(colon + 1);

        if (name == "string") {
            // No-op: all input values are strings in this validator
        }
        else if (name == "numeric") {
            if (!is_numeric(value))
                add_error(field, "numeric", "The " + field + " must be a number.");
        }
        else if (name == "integer") {
            if (!is_integer(value))
                add_error(field, "integer", "The " + field + " must be an integer.");
        }
        else if (name == "boolean") {
            static const std::unordered_set<std::string> bools{
                "true","false","1","0","yes","no"};
            if (!bools.count(value))
                add_error(field, "boolean", "The " + field + " must be a boolean.");
        }
        else if (name == "email") {
            if (!is_email(value))
                add_error(field, "email", "The " + field + " must be a valid email address.");
        }
        else if (name == "url") {
            if (!value.starts_with("http://") && !value.starts_with("https://"))
                add_error(field, "url", "The " + field + " must be a valid URL.");
        }
        else if (name == "alpha") {
            if (!std::all_of(value.begin(), value.end(),
                             [](unsigned char c) { return std::isalpha(c); }))
                add_error(field, "alpha", "The " + field + " must only contain letters.");
        }
        else if (name == "alpha_num") {
            if (!std::all_of(value.begin(), value.end(),
                             [](unsigned char c) { return std::isalnum(c); }))
                add_error(field, "alpha_num",
                          "The " + field + " must only contain letters and numbers.");
        }
        else if (name == "alpha_dash") {
            if (!std::all_of(value.begin(), value.end(), [](unsigned char c) {
                    return std::isalnum(c) || c == '_' || c == '-';
                }))
                add_error(field, "alpha_dash",
                          "The " + field + " must only contain letters, numbers, dashes and underscores.");
        }
        else if (name == "min") {
            double n = std::stod(params);
            if (is_numeric(value) && std::stod(value) < n)
                add_error(field, "min", "The " + field + " must be at least " + params + ".");
            else if (!is_numeric(value) && static_cast<double>(value.size()) < n)
                add_error(field, "min",
                          "The " + field + " must be at least " + params + " characters.");
        }
        else if (name == "max") {
            double n = std::stod(params);
            if (is_numeric(value) && std::stod(value) > n)
                add_error(field, "max", "The " + field + " must not be greater than " + params + ".");
            else if (!is_numeric(value) && static_cast<double>(value.size()) > n)
                add_error(field, "max",
                          "The " + field + " must not be greater than " + params + " characters.");
        }
        else if (name == "between") {
            auto comma = params.find(',');
            double lo = std::stod(params.substr(0, comma));
            double hi = std::stod(params.substr(comma + 1));
            if (is_numeric(value)) {
                double v = std::stod(value);
                if (v < lo || v > hi)
                    add_error(field, "between",
                              "The " + field + " must be between " + params + ".");
            } else {
                auto sz = static_cast<double>(value.size());
                if (sz < lo || sz > hi)
                    add_error(field, "between",
                              "The " + field + " must be between " + params + " characters.");
            }
        }
        else if (name == "size") {
            double n = std::stod(params);
            if (is_numeric(value) && std::stod(value) != n)
                add_error(field, "size", "The " + field + " must be " + params + ".");
            else if (!is_numeric(value) && static_cast<double>(value.size()) != n)
                add_error(field, "size",
                          "The " + field + " must be " + params + " characters.");
        }
        else if (name == "min_digits") {
            int64_t n = std::stoll(params);
            // Count significant digits (digits of integer part)
            std::string stripped = value;
            if (!stripped.empty() && (stripped[0] == '-' || stripped[0] == '+'))
                stripped = stripped.substr(1);
            if (static_cast<int64_t>(stripped.size()) < n)
                add_error(field, "min_digits",
                          "The " + field + " must have at least " + params + " digits.");
        }
        else if (name == "max_digits") {
            int64_t n = std::stoll(params);
            std::string stripped = value;
            if (!stripped.empty() && (stripped[0] == '-' || stripped[0] == '+'))
                stripped = stripped.substr(1);
            if (static_cast<int64_t>(stripped.size()) > n)
                add_error(field, "max_digits",
                          "The " + field + " must not have more than " + params + " digits.");
        }
        else if (name == "in") {
            auto options = split(params, ',');
            if (!contains(options, value))
                add_error(field, "in",
                          "The selected " + field + " is invalid.");
        }
        else if (name == "not_in") {
            auto options = split(params, ',');
            if (contains(options, value))
                add_error(field, "not_in",
                          "The selected " + field + " is invalid.");
        }
        else if (name == "confirmed") {
            auto conf_key = field + "_confirmation";
            auto it = input_.find(conf_key);
            if (it == input_.end() || it->second != value)
                add_error(field, "confirmed",
                          "The " + field + " confirmation does not match.");
        }
        else if (name == "same") {
            auto it = input_.find(params);
            if (it == input_.end() || it->second != value)
                add_error(field, "same",
                          "The " + field + " and " + params + " must match.");
        }
        else if (name == "different") {
            auto it = input_.find(params);
            if (it != input_.end() && it->second == value)
                add_error(field, "different",
                          "The " + field + " and " + params + " must be different.");
        }
        else if (name == "starts_with") {
            auto options = split(params, ',');
            bool ok = false;
            for (const auto &pfx : options) if (value.starts_with(pfx)) { ok = true; break; }
            if (!ok)
                add_error(field, "starts_with",
                          "The " + field + " must start with one of: " + params + ".");
        }
        else if (name == "ends_with") {
            auto options = split(params, ',');
            bool ok = false;
            for (const auto &sfx : options) if (value.ends_with(sfx)) { ok = true; break; }
            if (!ok)
                add_error(field, "ends_with",
                          "The " + field + " must end with one of: " + params + ".");
        }
        else if (name == "regex") {
            try {
                std::regex re(params, std::regex::ECMAScript);
                if (!std::regex_search(value, re))
                    add_error(field, "regex",
                              "The " + field + " format is invalid.");
            } catch (const std::regex_error &) {
                add_error(field, "regex", "The " + field + " regex pattern is invalid.");
            }
        }
        // unknown rules are silently ignored (forward-compatible)
    }

    // ---- helpers ----------------------------------------------------------
    void add_error(const std::string &field, const std::string &rule,
                   const std::string &default_msg) {
        auto key = field + "." + rule;
        auto it  = custom_messages_.find(key);
        errors_.add(field, it != custom_messages_.end() ? it->second : default_msg);
    }

    static bool is_numeric(const std::string &s) {
        if (s.empty()) return false;
        try {
            size_t pos;
            std::stod(s, &pos);
            return pos == s.size();
        } catch (...) { return false; }
    }

    static bool is_integer(const std::string &s) {
        if (s.empty()) return false;
        size_t i = 0;
        if (s[0] == '-' || s[0] == '+') ++i;
        if (i == s.size()) return false;
        for (; i < s.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
        return true;
    }

    static bool is_email(const std::string &s) {
        // minimal: has exactly one '@', at least one char before it,
        // at least one dot after it, and nothing empty
        auto at = s.find('@');
        if (at == std::string::npos || at == 0) return false;
        auto domain = s.substr(at + 1);
        auto dot = domain.rfind('.');
        return dot != std::string::npos && dot > 0 && dot < domain.size() - 1;
    }

    static std::vector<std::string> split(const std::string &s, char delim) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) {
            if (c == delim) { out.push_back(cur); cur.clear(); }
            else { cur += c; }
        }
        out.push_back(cur);
        return out;
    }

    static bool contains(const std::vector<std::string> &v, const std::string &s) {
        for (const auto &x : v) if (x == s) return true;
        return false;
    }

    const Input   &input_;
    const Rules    rules_;
    Messages       custom_messages_;
    ValidationErrors errors_;
};

} // namespace caramel
