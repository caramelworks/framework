#pragma once
// caramel/translation/translator.hpp
// Laravel-compatible translation/localization (i18n).
//
// Features:
//   - Load translations from in-memory maps (JSON file loading via filesystem)
//   - __("messages.welcome")          → "Welcome!"
//   - __("messages.hello", {{"name","Alice"}}) → "Hello, Alice!"
//   - trans_choice("apples", 1)       → "1 apple"
//   - trans_choice("apples", 3)       → "3 apples"
//   - Fallback locale
//   - Plural forms: "one apple|many apples" or "{1}one apple|{2,*}many apples"
//
// Translation storage:
//   translator.add_translations("en", "messages", {
//       {"welcome", "Welcome!"},
//       {"hello",   "Hello, :name!"},
//   });
//   translator.set_locale("en");
//   translator.get("messages.welcome");         // → "Welcome!"
//   translator.get("messages.hello", {{"name","Bob"}}); // → "Hello, Bob!"

#include <cstdint>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// Translator
// ---------------------------------------------------------------------------
class Translator {
public:
    using Replacements = std::unordered_map<std::string, std::string>;
    // translations_[locale][group][key] = string
    using TranslationMap = std::unordered_map<std::string,
                               std::unordered_map<std::string,
                                   std::unordered_map<std::string, std::string>>>;

    explicit Translator(std::string locale = "en", std::string fallback_locale = "en")
        : locale_(std::move(locale)), fallback_(std::move(fallback_locale)) {}

    // ---- configuration ----

    void set_locale(const std::string &locale) { locale_ = locale; }
    const std::string &locale() const { return locale_; }

    void set_fallback(const std::string &fallback) { fallback_ = fallback; }
    const std::string &fallback() const { return fallback_; }

    // Add translations for a given locale and group
    void add_translations(const std::string &locale,
                          const std::string &group,
                          std::unordered_map<std::string, std::string> entries) {
        for (auto &[key, value] : entries)
            translations_[locale][group][key] = std::move(value);
    }

    // Set a single translation
    void set(const std::string &locale, const std::string &key,
             const std::string &value) {
        auto [group, leaf] = split_key(key);
        translations_[locale][group][leaf] = value;
    }

    // ---- retrieval ----

    // Get translation by "group.key" for the current locale.
    // Returns the key itself if not found (Laravel behaviour).
    std::string get(const std::string &key,
                    const Replacements &replacements = {}) const {
        auto [group, leaf] = split_key(key);
        // Try current locale
        if (auto v = find(locale_, group, leaf))
            return replace(*v, replacements);
        // Try fallback locale
        if (locale_ != fallback_)
            if (auto v = find(fallback_, group, leaf))
                return replace(*v, replacements);
        return key; // Laravel: return the key if not found
    }

    // Check whether a translation exists
    bool has(const std::string &key) const {
        auto [group, leaf] = split_key(key);
        return find(locale_, group, leaf).has_value()
            || find(fallback_, group, leaf).has_value();
    }

    // ---- pluralisation ----

    // trans_choice("key.plural_key", count, {replacements})
    // Translation value is "singular|plural" or "{1}singular|{2,*}plural" etc.
    std::string choice(const std::string &key, int64_t count,
                       Replacements replacements = {}) const {
        replacements["count"] = std::to_string(count);
        std::string raw = get(key, {});  // get without replacements first
        std::string selected = choose_plural(raw, count);
        return replace(selected, replacements);
    }

    // ---- all translations for a locale/group ----
    std::unordered_map<std::string, std::string>
    all(const std::string &locale, const std::string &group) const {
        auto it1 = translations_.find(locale);
        if (it1 == translations_.end()) return {};
        auto it2 = it1->second.find(group);
        if (it2 == it1->second.end()) return {};
        return it2->second;
    }

private:
    std::string locale_;
    std::string fallback_;
    TranslationMap translations_;

    static std::pair<std::string, std::string> split_key(const std::string &key) {
        auto dot = key.find('.');
        if (dot == std::string::npos) return {"*", key};
        return {key.substr(0, dot), key.substr(dot + 1)};
    }

    std::optional<std::string> find(const std::string &locale,
                                    const std::string &group,
                                    const std::string &leaf) const {
        auto it1 = translations_.find(locale);
        if (it1 == translations_.end()) return std::nullopt;
        auto it2 = it1->second.find(group);
        if (it2 == it1->second.end()) return std::nullopt;
        auto it3 = it2->second.find(leaf);
        if (it3 == it2->second.end()) return std::nullopt;
        return it3->second;
    }

    // Replace :placeholder tokens with values from the map
    static std::string replace(std::string s, const Replacements &reps) {
        for (auto &[key, val] : reps) {
            // Replace :key and :Key (capitalised first letter)
            std::string needle = ":" + key;
            std::string upper_needle = ":" + std::string(1, std::toupper(key[0]))
                                       + key.substr(1);
            replace_all_in(s, needle, val);
            replace_all_in(s, upper_needle, [&val]{
                std::string r = val;
                if (!r.empty()) r[0] = std::toupper(r[0]);
                return r;
            }());
        }
        return s;
    }

    static void replace_all_in(std::string &s,
                                const std::string &from,
                                const std::string &to) {
        std::string::size_type pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    }

    // Choose the right plural form for `count`.
    // Formats:
    //   "one apple|many apples"              → splits on |
    //   "{0}no apples|{1}one apple|{2,*}many apples" → range syntax
    static std::string choose_plural(const std::string &raw, int64_t count) {
        // Try range syntax first: "{0}...|{1}...|{2,*}..."
        if (raw.find('{') != std::string::npos) {
            // Split by | (outside braces)
            std::vector<std::string> segments = split_segments(raw);
            for (auto &seg : segments) {
                if (seg.empty()) continue;
                if (seg[0] == '{') {
                    auto close = seg.find('}');
                    if (close == std::string::npos) continue;
                    std::string range = seg.substr(1, close - 1);
                    std::string text  = seg.substr(close + 1);
                    if (matches_range(range, count)) return text;
                } else {
                    return seg;
                }
            }
            return raw;
        }

        // Simple "singular|plural" or "one|few|many" (English: 0=plural, 1=singular)
        std::vector<std::string> parts = split_segments(raw);
        if (parts.empty()) return raw;
        if (parts.size() == 1) return parts[0];
        // English rule: 1 = singular (index 0), else plural (index 1+)
        if (count == 1) return parts[0];
        return parts.size() > 1 ? parts[1] : parts[0];
    }

    // Split "a|b|c" respecting {…} blocks (which may contain |)
    static std::vector<std::string> split_segments(const std::string &s) {
        std::vector<std::string> result;
        std::string cur;
        int depth = 0;
        for (char c : s) {
            if (c == '{') { ++depth; cur += c; }
            else if (c == '}') { --depth; cur += c; }
            else if (c == '|' && depth == 0) {
                result.push_back(cur);
                cur.clear();
            } else { cur += c; }
        }
        result.push_back(cur);
        return result;
    }

    // Parse range "N" or "N,M" or "N,*" and check if count falls in it
    static bool matches_range(const std::string &range, int64_t count) {
        auto comma = range.find(',');
        if (comma == std::string::npos) {
            return count == std::stoll(range);
        }
        int64_t lo = std::stoll(range.substr(0, comma));
        std::string hi_str = range.substr(comma + 1);
        if (hi_str == "*") return count >= lo;
        int64_t hi = std::stoll(hi_str);
        return count >= lo && count <= hi;
    }
};

// ---------------------------------------------------------------------------
// Lang — static facade (singleton Translator)
// ---------------------------------------------------------------------------
class Lang {
public:
    static Translator &instance() {
        static Translator t;
        return t;
    }

    static std::string get(const std::string &key,
                           const Translator::Replacements &reps = {}) {
        return instance().get(key, reps);
    }

    static std::string choice(const std::string &key, int64_t count,
                              Translator::Replacements reps = {}) {
        return instance().choice(key, count, std::move(reps));
    }

    static void set_locale(const std::string &locale) {
        instance().set_locale(locale);
    }

    static void add(const std::string &locale, const std::string &group,
                    std::unordered_map<std::string, std::string> entries) {
        instance().add_translations(locale, group, std::move(entries));
    }
};

// Convenience free function __ (like Laravel's __())
inline std::string __(const std::string &key,
                      const Translator::Replacements &reps = {}) {
    return Lang::get(key, reps);
}

} // namespace caramel
