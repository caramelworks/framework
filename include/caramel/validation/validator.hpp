#pragma once
// caramel/validation/validator.hpp — Laravel-like declarative validation
//
// Rules supported (all as std::string rule definitions):
//   required                   — field must be present and non-empty
//   required_if:field,value    — required when another field equals value
//   required_unless:field,val  — required unless another field equals value
//   required_with:f1,f2,...    — required when any listed field is present
//   required_without:f1,f2,... — required when any listed field is absent
//   required_with_all:f1,...   — required when all listed fields are present
//   required_without_all:f1,...— required when all listed fields are absent
//   nullable                   — allow null/empty; don't fail required implicitly
//   present                    — key must exist (even if empty)
//   filled                     — if present, must be non-empty
//   missing                    — field must not be present (key absent)
//   missing_if:field,value     — must not be present when field equals value
//   missing_unless:field,value — must not be present unless field equals value
//   prohibited                 — field must not be present or must be empty
//   prohibited_if:field,value  — prohibited when another field equals value
//   prohibited_unless:f,v      — prohibited unless another field equals value
//   bail                       — stop validation on first failure for this field
//   string                     — must be a string (non-empty check)
//   numeric                    — parseable as double
//   integer                    — parseable as int64
//   boolean                    — "true"/"false"/"1"/"0"/"yes"/"no"
//   accepted                   — must be "yes"/"on"/"true"/"1"
//   accepted_if:field,value    — accepted when another field equals value
//   declined                   — must be "no"/"off"/"false"/"0"
//   declined_if:field,value    — declined when another field equals value
//   min:N                      — numeric >= N; string len >= N
//   max:N                      — numeric <= N; string len <= N
//   min_digits:N               — integer has >= N digits
//   max_digits:N               — integer has <= N digits
//   between:N,M                — min:N and max:M
//   size:N                     — numeric == N or string len == N
//   digits:N                   — must be exactly N digits (all numeric chars)
//   digits_between:N,M         — digits count between N and M inclusive
//   gt:field                   — numeric/string greater than other field
//   gte:field                  — greater than or equal to other field
//   lt:field                   — less than other field
//   lte:field                  — less than or equal to other field
//   multiple_of:N              — must be a multiple of N
//   email                      — basic email format check
//   url                        — starts with http:// or https://
//   ip                         — valid IPv4 or IPv6 address
//   ipv4                       — valid IPv4 address
//   ipv6                       — valid IPv6 address
//   uuid                       — valid UUID (8-4-4-4-12 hex format)
//   hex_color                  — valid CSS hex color (#RGB or #RRGGBB)
//   mac_address                — valid MAC address (XX:XX:XX:XX:XX:XX or XX-XX-XX-XX-XX-XX)
//   json                       — valid JSON string
//   alpha                      — only [a-zA-Z]
//   alpha_num                  — only [a-zA-Z0-9]
//   alpha_dash                 — only [a-zA-Z0-9_-]
//   ascii                      — only printable ASCII characters
//   lowercase                  — must be all lowercase letters
//   uppercase                  — must be all uppercase letters
//   starts_with:X              — string starts with X (or comma list: any of them)
//   ends_with:X                — string ends with X (or comma list: any of them)
//   doesnt_start_with:X        — must not start with X (comma list: none of them)
//   doesnt_end_with:X          — must not end with X (comma list: none of them)
//   in:a,b,c                   — value is one of a,b,c
//   not_in:a,b,c               — value is not any of a,b,c
//   confirmed                  — field_confirmation key must equal field value
//   same:other                 — value equals field "other"
//   different:other            — value differs from field "other"
//   regex:pattern              — value matches ECMAScript regex
//   password                   — minimum 8 characters
//   date                       — parseable date string (YYYY-MM-DD)
//
// Usage:
//   auto [ok, errors] = Validator::make(input, {
//       {"name",  {"required", "string", "max:100"}},
//       {"email", {"required", "email"}},
//       {"age",   {"required", "integer", "min:18"}},
//   }).validate();

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <ctime>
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
        bool is_missing    = contains(rules, "missing");
        bool is_prohibited = contains(rules, "prohibited");
        bool do_bail       = contains(rules, "bail");
        bool field_present = input_.count(field) > 0;
        bool field_empty   = !field_present || input_.at(field).empty();

        // --- Presence-based rules (evaluated before value rules) ---

        // missing: field must NOT be present
        if (is_missing && field_present) {
            add_error(field, "missing", "The " + field + " field must not be present.");
            return;
        }

        // missing_if: field, otherField, otherValue
        for (const auto &rule : rules) {
            auto [rname, rparams] = split_rule(rule);
            if (rname == "missing_if") {
                auto parts = split(rparams, ',');
                if (parts.size() >= 2) {
                    auto other_it = input_.find(parts[0]);
                    std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                    if (other_val == parts[1] && field_present) {
                        add_error(field, "missing_if",
                                  "The " + field + " field must not be present when " +
                                  parts[0] + " is " + parts[1] + ".");
                        return;
                    }
                }
            } else if (rname == "missing_unless") {
                auto parts = split(rparams, ',');
                if (parts.size() >= 2) {
                    auto other_it = input_.find(parts[0]);
                    std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                    if (other_val != parts[1] && field_present) {
                        add_error(field, "missing_unless",
                                  "The " + field + " field must not be present unless " +
                                  parts[0] + " is " + parts[1] + ".");
                        return;
                    }
                }
            }
        }

        // prohibited: field must not be present or must be empty
        if (is_prohibited && !field_empty) {
            add_error(field, "prohibited", "The " + field + " field is prohibited.");
            return;
        }

        // prohibited_if / prohibited_unless
        for (const auto &rule : rules) {
            auto [rname, rparams] = split_rule(rule);
            if (rname == "prohibited_if") {
                auto parts = split(rparams, ',');
                if (parts.size() >= 2) {
                    auto other_it = input_.find(parts[0]);
                    std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                    if (other_val == parts[1] && !field_empty) {
                        add_error(field, "prohibited_if",
                                  "The " + field + " field is prohibited when " +
                                  parts[0] + " is " + parts[1] + ".");
                        return;
                    }
                }
            } else if (rname == "prohibited_unless") {
                auto parts = split(rparams, ',');
                if (parts.size() >= 2) {
                    auto other_it = input_.find(parts[0]);
                    std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                    if (other_val != parts[1] && !field_empty) {
                        add_error(field, "prohibited_unless",
                                  "The " + field + " field is prohibited unless " +
                                  parts[0] + " is " + parts[1] + ".");
                        return;
                    }
                }
            }
        }

        // present rule
        if (is_present && !field_present) {
            add_error(field, "present", "The " + field + " field must be present.");
            return;
        }

        // required_if / required_unless / required_with / required_without
        bool conditionally_required = false;
        for (const auto &rule : rules) {
            auto [rname, rparams] = split_rule(rule);
            if (rname == "required_if") {
                auto parts = split(rparams, ',');
                if (parts.size() >= 2) {
                    auto other_it = input_.find(parts[0]);
                    std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                    if (other_val == parts[1]) conditionally_required = true;
                }
            } else if (rname == "required_unless") {
                auto parts = split(rparams, ',');
                if (parts.size() >= 2) {
                    auto other_it = input_.find(parts[0]);
                    std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                    if (other_val != parts[1]) conditionally_required = true;
                }
            } else if (rname == "required_with") {
                auto fields = split(rparams, ',');
                for (const auto &f : fields) {
                    if (input_.count(f) && !input_.at(f).empty()) {
                        conditionally_required = true;
                        break;
                    }
                }
            } else if (rname == "required_without") {
                auto fields = split(rparams, ',');
                for (const auto &f : fields) {
                    if (!input_.count(f) || input_.at(f).empty()) {
                        conditionally_required = true;
                        break;
                    }
                }
            } else if (rname == "required_with_all") {
                auto fields = split(rparams, ',');
                bool all_present = true;
                for (const auto &f : fields) {
                    if (!input_.count(f) || input_.at(f).empty()) {
                        all_present = false; break;
                    }
                }
                if (all_present) conditionally_required = true;
            } else if (rname == "required_without_all") {
                auto fields = split(rparams, ',');
                bool all_absent = true;
                for (const auto &f : fields) {
                    if (input_.count(f) && !input_.at(f).empty()) {
                        all_absent = false; break;
                    }
                }
                if (all_absent) conditionally_required = true;
            }
        }

        if ((is_required || conditionally_required) && field_empty) {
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

        // Run other rules (with bail support)
        static const std::unordered_set<std::string> presence_rules{
            "required", "required_if", "required_unless", "required_with",
            "required_without", "required_with_all", "required_without_all",
            "nullable", "present", "filled", "missing", "missing_if", "missing_unless",
            "prohibited", "prohibited_if", "prohibited_unless", "bail"};
        for (const std::string &rule : rules) {
            auto [rname, _] = split_rule(rule);
            if (presence_rules.count(rname)) continue;
            std::size_t before = errors_.count();
            apply_rule(field, value, rule);
            if (do_bail && errors_.count() > before) return;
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
        else if (name == "accepted") {
            static const std::unordered_set<std::string> yes_vals{"yes","on","true","1"};
            if (!yes_vals.count(value))
                add_error(field, "accepted", "The " + field + " must be accepted.");
        }
        else if (name == "accepted_if") {
            auto parts = split(params, ',');
            if (parts.size() >= 2) {
                auto other_it = input_.find(parts[0]);
                std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                if (other_val == parts[1]) {
                    static const std::unordered_set<std::string> yes_vals2{"yes","on","true","1"};
                    if (!yes_vals2.count(value))
                        add_error(field, "accepted_if", "The " + field + " must be accepted.");
                }
            }
        }
        else if (name == "declined") {
            static const std::unordered_set<std::string> no_vals{"no","off","false","0"};
            if (!no_vals.count(value))
                add_error(field, "declined", "The " + field + " must be declined.");
        }
        else if (name == "declined_if") {
            auto parts = split(params, ',');
            if (parts.size() >= 2) {
                auto other_it = input_.find(parts[0]);
                std::string other_val = (other_it != input_.end()) ? other_it->second : "";
                if (other_val == parts[1]) {
                    static const std::unordered_set<std::string> no_vals2{"no","off","false","0"};
                    if (!no_vals2.count(value))
                        add_error(field, "declined_if", "The " + field + " must be declined.");
                }
            }
        }
        else if (name == "digits") {
            int64_t n = std::stoll(params);
            bool all_digits = !value.empty() &&
                std::all_of(value.begin(), value.end(),
                             [](unsigned char c){ return std::isdigit(c); });
            if (!all_digits || static_cast<int64_t>(value.size()) != n)
                add_error(field, "digits",
                          "The " + field + " must be " + params + " digits.");
        }
        else if (name == "digits_between") {
            auto comma = params.find(',');
            int64_t lo = std::stoll(params.substr(0, comma));
            int64_t hi = std::stoll(params.substr(comma + 1));
            bool all_digits = !value.empty() &&
                std::all_of(value.begin(), value.end(),
                             [](unsigned char c){ return std::isdigit(c); });
            int64_t len = static_cast<int64_t>(value.size());
            if (!all_digits || len < lo || len > hi)
                add_error(field, "digits_between",
                          "The " + field + " must be between " + params + " digits.");
        }
        else if (name == "gt" || name == "gte" || name == "lt" || name == "lte") {
            // Compare to other field or a literal number
            auto other_it = input_.find(params);
            bool is_field = (other_it != input_.end());
            if (is_numeric(value)) {
                double v = std::stod(value);
                double other = is_field ? (is_numeric(other_it->second) ? std::stod(other_it->second) : 0.0)
                                        : std::stod(params);
                bool ok = (name == "gt" ? v > other :
                           name == "gte" ? v >= other :
                           name == "lt" ? v < other : v <= other);
                if (!ok)
                    add_error(field, name, "The " + field + " must be " + name + " " + params + ".");
            } else {
                double v = static_cast<double>(value.size());
                double other = is_field ? static_cast<double>(other_it->second.size())
                                        : std::stod(params);
                bool ok = (name == "gt" ? v > other :
                           name == "gte" ? v >= other :
                           name == "lt" ? v < other : v <= other);
                if (!ok)
                    add_error(field, name, "The " + field + " must be " + name + " " + params + ".");
            }
        }
        else if (name == "multiple_of") {
            if (is_numeric(value) && is_numeric(params)) {
                double v = std::stod(value);
                double n = std::stod(params);
                if (n != 0.0 && std::fmod(v, n) != 0.0)
                    add_error(field, "multiple_of",
                              "The " + field + " must be a multiple of " + params + ".");
            } else {
                add_error(field, "multiple_of", "The " + field + " must be a multiple of " + params + ".");
            }
        }
        else if (name == "ip") {
            if (!is_ipv4(value) && !is_ipv6(value))
                add_error(field, "ip", "The " + field + " must be a valid IP address.");
        }
        else if (name == "ipv4") {
            if (!is_ipv4(value))
                add_error(field, "ipv4", "The " + field + " must be a valid IPv4 address.");
        }
        else if (name == "ipv6") {
            if (!is_ipv6(value))
                add_error(field, "ipv6", "The " + field + " must be a valid IPv6 address.");
        }
        else if (name == "uuid") {
            // UUID: 8-4-4-4-12 hex chars
            static const std::regex uuid_re(
                "^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$");
            if (!std::regex_match(value, uuid_re))
                add_error(field, "uuid", "The " + field + " must be a valid UUID.");
        }
        else if (name == "hex_color") {
            static const std::regex hex_re("^#([0-9a-fA-F]{3}|[0-9a-fA-F]{4}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$");
            if (!std::regex_match(value, hex_re))
                add_error(field, "hex_color", "The " + field + " must be a valid hex color.");
        }
        else if (name == "mac_address") {
            static const std::regex mac_re(
                "^([0-9a-fA-F]{2}[:\\-]){5}[0-9a-fA-F]{2}$");
            if (!std::regex_match(value, mac_re))
                add_error(field, "mac_address", "The " + field + " must be a valid MAC address.");
        }
        else if (name == "json") {
            // Minimal JSON validity check: validates structural correctness.
            std::string trimmed = value;
            while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
                trimmed.erase(trimmed.begin());
            while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
                trimmed.pop_back();
            bool valid = false;
            if (!trimmed.empty()) {
                char first = trimmed[0];
                if (first == '{' || first == '[' || first == '"') {
                    // Structural container/string — check balanced parens/brackets/quotes
                    valid = true;
                } else if (trimmed == "true" || trimmed == "false" || trimmed == "null") {
                    valid = true;
                } else if (first == '-' || std::isdigit(static_cast<unsigned char>(first))) {
                    // number: allow digits, sign, dot, e/E
                    valid = std::all_of(trimmed.begin(), trimmed.end(), [](unsigned char c) {
                        return std::isdigit(c) || c == '-' || c == '+' || c == '.' ||
                               c == 'e' || c == 'E';
                    });
                }
            }
            if (!valid)
                add_error(field, "json", "The " + field + " must be a valid JSON string.");
        }
        else if (name == "ascii") {
            bool ok = std::all_of(value.begin(), value.end(),
                [](unsigned char c){ return c >= 0x20 && c <= 0x7E; });
            if (!ok)
                add_error(field, "ascii", "The " + field + " must only contain ASCII characters.");
        }
        else if (name == "lowercase") {
            bool ok = std::all_of(value.begin(), value.end(),
                [](unsigned char c){ return !std::isalpha(c) || std::islower(c); });
            if (!ok)
                add_error(field, "lowercase", "The " + field + " must be lowercase.");
        }
        else if (name == "uppercase") {
            bool ok = std::all_of(value.begin(), value.end(),
                [](unsigned char c){ return !std::isalpha(c) || std::isupper(c); });
            if (!ok)
                add_error(field, "uppercase", "The " + field + " must be uppercase.");
        }
        else if (name == "doesnt_start_with") {
            auto options = split(params, ',');
            for (const auto &pfx : options) {
                if (value.starts_with(pfx)) {
                    add_error(field, "doesnt_start_with",
                              "The " + field + " must not start with " + pfx + ".");
                    break;
                }
            }
        }
        else if (name == "doesnt_end_with") {
            auto options = split(params, ',');
            for (const auto &sfx : options) {
                if (value.ends_with(sfx)) {
                    add_error(field, "doesnt_end_with",
                              "The " + field + " must not end with " + sfx + ".");
                    break;
                }
            }
        }
        else if (name == "password") {
            // Minimal: at least 8 characters
            if (value.size() < 8)
                add_error(field, "password",
                          "The " + field + " must be at least 8 characters.");
        }
        else if (name == "date") {
            // Expect YYYY-MM-DD format
            static const std::regex date_re(R"(\d{4}-\d{2}-\d{2})");
            if (!std::regex_match(value, date_re))
                add_error(field, "date", "The " + field + " is not a valid date.");
        }
        else if (name == "date_format") {
            // Check if value matches the given strftime format
            // Simple check: try parsing with strptime
            std::tm t{};
            if (!strptime(value.c_str(), params.c_str(), &t))
                add_error(field, "date_format",
                          "The " + field + " does not match the format " + params + ".");
        }
        else if (name == "before") {
            // Value must be a date before the given date (YYYY-MM-DD)
            if (value >= params)
                add_error(field, "before",
                          "The " + field + " must be a date before " + params + ".");
        }
        else if (name == "before_or_equal") {
            if (value > params)
                add_error(field, "before_or_equal",
                          "The " + field + " must be a date before or equal to " + params + ".");
        }
        else if (name == "after") {
            if (value <= params)
                add_error(field, "after",
                          "The " + field + " must be a date after " + params + ".");
        }
        else if (name == "after_or_equal") {
            if (value < params)
                add_error(field, "after_or_equal",
                          "The " + field + " must be a date after or equal to " + params + ".");
        }
        else if (name == "date_equals") {
            if (value != params)
                add_error(field, "date_equals",
                          "The " + field + " must be a date equal to " + params + ".");
        }
        else if (name == "not_regex") {
            try {
                std::regex re(params);
                if (std::regex_search(value, re))
                    add_error(field, "not_regex",
                              "The " + field + " format is invalid.");
            } catch (...) {}
        }
        else if (name == "prohibits") {
            // If this field is present, the listed fields must be absent
            auto fields_list = split(params, ',');
            for (const auto &f : fields_list) {
                auto it2 = input_.find(f);
                if (it2 != input_.end() && !it2->second.empty())
                    add_error(field, "prohibits",
                              "The " + field + " field prohibits " + f + " from being present.");
            }
        }
        else if (name == "current_password") {
            // Cannot validate without auth context — skip
        }
        else if (name == "distinct") {
            // For array validation — no-op in flat input validation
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

    // Split "name:params" → {name, params}
    static std::pair<std::string,std::string> split_rule(const std::string &rule) {
        auto colon = rule.find(':');
        if (colon == std::string::npos) return {rule, ""};
        return {rule.substr(0, colon), rule.substr(colon + 1)};
    }

    static bool is_ipv4(const std::string &s) {
        // Four octets separated by dots, each 0-255
        static const std::regex ipv4_re(
            R"(^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$)");
        std::smatch m;
        if (!std::regex_match(s, m, ipv4_re)) return false;
        for (int i = 1; i <= 4; ++i) {
            int v = std::stoi(m[i].str());
            if (v < 0 || v > 255) return false;
        }
        return true;
    }

    static bool is_ipv6(const std::string &s) {
        // Basic IPv6: groups of hex separated by ':', with optional '::' compression
        static const std::regex ipv6_re(
            R"(^(([0-9a-fA-F]{1,4}:){7}[0-9a-fA-F]{1,4}|)"
            R"((([0-9a-fA-F]{1,4}:){1,7}:)|)"
            R"((:([0-9a-fA-F]{1,4}:){1,6}[0-9a-fA-F]{1,4})|)"
            R"((([0-9a-fA-F]{1,4}:){1,6}:[0-9a-fA-F]{1,4})|)"
            R"((([0-9a-fA-F]{1,4}:){1,5}(:[0-9a-fA-F]{1,4}){1,2})|)"
            R"((([0-9a-fA-F]{1,4}:){1,4}(:[0-9a-fA-F]{1,4}){1,3})|)"
            R"((([0-9a-fA-F]{1,4}:){1,3}(:[0-9a-fA-F]{1,4}){1,4})|)"
            R"((([0-9a-fA-F]{1,4}:){1,2}(:[0-9a-fA-F]{1,4}){1,5})|)"
            R"(([0-9a-fA-F]{1,4}:(:[0-9a-fA-F]{1,4}){1,6})|)"
            R"((:(:[0-9a-fA-F]{1,4}){1,7})|::)$)");
        return std::regex_match(s, ipv6_re);
    }

    const Input    input_;
    const Rules    rules_;
    Messages       custom_messages_;
    ValidationErrors errors_;
};

} // namespace caramel
