#pragma once
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#if __has_include(<openssl/rand.h>)
#  include <openssl/rand.h>
#endif

namespace caramel::str {

// Convert string to lowercase.
inline std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Convert string to uppercase.
inline std::string upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

// Remove leading and trailing ASCII whitespace.
inline std::string trim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string::npos)
        return {};
    const auto last = s.find_last_not_of(" \t\r\n\f\v");
    return s.substr(first, last - first + 1);
}

// Remove leading ASCII whitespace.
inline std::string ltrim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n\f\v");
    return first == std::string::npos ? std::string{} : s.substr(first);
}

// Remove trailing ASCII whitespace.
inline std::string rtrim(std::string s) {
    const auto last = s.find_last_not_of(" \t\r\n\f\v");
    return last == std::string::npos ? std::string{} : s.substr(0, last + 1);
}

// Return true if `s` starts with `prefix`.
inline bool starts_with(std::string_view s, std::string_view prefix) noexcept {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

// Return true if `s` ends with `suffix`.
inline bool ends_with(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

// Return true if `s` contains `needle`.
inline bool contains(std::string_view s, std::string_view needle) noexcept {
    return s.find(needle) != std::string_view::npos;
}

// Replace every non-overlapping occurrence of `from` with `to`.
inline std::string replace_all(std::string s, std::string_view from, std::string_view to) {
    if (from.empty())
        return s;
    std::size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

// Split `s` on every occurrence of `delim`; empty tokens are preserved.
inline std::vector<std::string> split(std::string_view s, std::string_view delim) {
    std::vector<std::string> result;
    if (delim.empty()) {
        result.emplace_back(s);
        return result;
    }
    std::size_t start = 0;
    std::size_t pos;
    while ((pos = s.find(delim, start)) != std::string_view::npos) {
        result.emplace_back(s.substr(start, pos - start));
        start = pos + delim.size();
    }
    result.emplace_back(s.substr(start));
    return result;
}

// Join `parts` with `sep` between consecutive elements.
inline std::string join(const std::vector<std::string> &parts, std::string_view sep) {
    std::string result;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i)
            result += sep;
        result += parts[i];
    }
    return result;
}

// Convert "CamelCase" or "camelCase" to "camel_case" (snake_case).
// Inserts '_' before each uppercase letter that follows a lowercase or digit.
inline std::string snake_case(std::string_view s) {
    std::string result;
    result.reserve(s.size() + 4);
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (std::isupper(static_cast<unsigned char>(c)) && i > 0) {
            const char prev = s[i - 1];
            if (std::islower(static_cast<unsigned char>(prev)) ||
                std::isdigit(static_cast<unsigned char>(prev)))
                result += '_';
        }
        result += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

// Convert "snake_case" to "CamelCase" (UpperCamelCase / PascalCase).
inline std::string camel_case(std::string_view s) {
    std::string result;
    result.reserve(s.size());
    bool capitalize = true;
    for (char c : s) {
        if (c == '_') {
            capitalize = true;
        } else if (capitalize) {
            result += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            capitalize = false;
        } else {
            result += c;
        }
    }
    return result;
}

// Convert "snake_case" to "lowerCamelCase".
inline std::string lower_camel_case(std::string_view s) {
    std::string result = camel_case(s);
    if (!result.empty())
        result[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(result[0])));
    return result;
}

// Return the number of non-overlapping occurrences of `needle` in `s`.
inline std::size_t count(std::string_view s, std::string_view needle) noexcept {
    if (needle.empty())
        return 0;
    std::size_t n = 0;
    std::size_t pos = 0;
    while ((pos = s.find(needle, pos)) != std::string_view::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

// Repeat string `n` times.
inline std::string repeat(std::string_view s, std::size_t n) {
    std::string result;
    result.reserve(s.size() * n);
    for (std::size_t i = 0; i < n; ++i)
        result += s;
    return result;
}

// Generate a random UUID v4 (xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx)
inline std::string uuid4() {
    uint8_t buf[16];
#if __has_include(<openssl/rand.h>)
    RAND_bytes(buf, 16);
#else
    if (FILE *f = std::fopen("/dev/urandom", "rb")) {
        (void)std::fread(buf, 1, 16, f);
        std::fclose(f);
    }
#endif
    // Set version 4 bits
    buf[6] = (buf[6] & 0x0F) | 0x40;
    // Set variant bits (10xx)
    buf[8] = (buf[8] & 0x3F) | 0x80;

    static constexpr char hex[] = "0123456789abcdef";
    std::string s;
    s.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += hex[buf[i] >> 4];
        s += hex[buf[i] & 0xF];
    }
    return s;
}

// Validate UUID v4 format (xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx)
inline bool is_uuid(const std::string &s) {
    if (s.size() != 36) return false;
    // dashes at positions 8, 13, 18, 23
    for (int p : {8, 13, 18, 23})
        if (s[p] != '-') return false;
    for (int i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) continue;
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    }
    return true;
}

// Convert to URL-friendly slug: "Hello World!" → "hello-world"
// Replaces spaces/non-alphanumeric with separator, trims separators.
inline std::string slug(std::string_view s, std::string_view separator = "-") {
    std::string result;
    result.reserve(s.size());
    bool last_was_sep = true; // trim leading
    for (unsigned char c : s) {
        if (std::isalnum(c)) {
            result += static_cast<char>(std::tolower(c));
            last_was_sep = false;
        } else if (!last_was_sep) {
            result += separator;
            last_was_sep = true;
        }
    }
    // trim trailing separator
    while (!result.empty() && result.back() == separator.back())
        result.pop_back();
    return result;
}

// Convert "snake_case" to "kebab-case".
inline std::string kebab(std::string_view s) {
    std::string result(s);
    std::replace(result.begin(), result.end(), '_', '-');
    return result;
}

// Convert to Title Case: each word's first letter capitalized.
inline std::string title(std::string_view s) {
    std::string result(s);
    bool next_upper = true;
    for (char &c : result) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            next_upper = true;
        } else if (next_upper) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            next_upper = false;
        }
    }
    return result;
}

// Convert "snake_case_string" or "camelCaseString" to "Snake Case String".
inline std::string headline(std::string_view s) {
    // First convert to snake_case, then title-case words split by underscore.
    std::string sn = snake_case(s);
    std::string result;
    bool capitalize = true;
    for (char c : sn) {
        if (c == '_') {
            result += ' ';
            capitalize = true;
        } else if (capitalize) {
            result += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            capitalize = false;
        } else {
            result += c;
        }
    }
    return result;
}

// Limit `s` to `limit` characters; append `end` if truncated.
inline std::string limit(std::string_view s, std::size_t lim = 100,
                         std::string_view end = "...") {
    if (s.size() <= lim) return std::string(s);
    return std::string(s.substr(0, lim)) + std::string(end);
}

// Limit to `max_words` words; append `end` if truncated.
inline std::string words(std::string_view s, std::size_t max_words = 100,
                         std::string_view end = "...") {
    std::size_t word_count = 0;
    std::size_t i = 0;
    while (i < s.size()) {
        // Skip whitespace
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i == s.size()) break;
        // A word
        ++word_count;
        std::size_t word_start = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (word_count == max_words) {
            // Check if there's more content
            std::size_t rest = i;
            while (rest < s.size() && std::isspace(static_cast<unsigned char>(s[rest]))) ++rest;
            if (rest < s.size()) {
                return std::string(s.substr(0, i)) + std::string(end);
            }
            break;
        }
    }
    return std::string(s);
}

// Count words in a string.
inline std::size_t word_count(std::string_view s) {
    std::size_t count = 0;
    bool in_word = false;
    for (unsigned char c : s) {
        if (std::isspace(c)) { in_word = false; }
        else if (!in_word) { in_word = true; ++count; }
    }
    return count;
}

// Left-pad `s` to at least `length` characters using `pad`.
inline std::string pad_left(std::string s, std::size_t length, char pad = ' ') {
    while (s.size() < length) s.insert(s.begin(), pad);
    return s;
}

// Right-pad `s` to at least `length` characters using `pad`.
inline std::string pad_right(std::string s, std::size_t length, char pad = ' ') {
    while (s.size() < length) s += pad;
    return s;
}

// Pad both sides of `s` to `length`; left side gets the extra char if odd.
inline std::string pad_both(std::string s, std::size_t length, char pad = ' ') {
    while (s.size() < length) {
        s.insert(s.begin(), pad);
        if (s.size() < length) s += pad;
    }
    return s;
}

// Ensure `s` starts with `prefix` (prepend if not already present).
inline std::string start(std::string s, std::string_view prefix) {
    if (!s.starts_with(prefix)) s.insert(0, prefix);
    return s;
}

// Ensure `s` ends with `suffix` (append if not already present).
inline std::string finish(std::string s, std::string_view suffix) {
    if (!s.ends_with(suffix)) s += suffix;
    return s;
}

// Return the substring before the first occurrence of `search`.
inline std::string before(std::string_view s, std::string_view search) {
    auto pos = s.find(search);
    return pos == std::string_view::npos ? std::string(s) : std::string(s.substr(0, pos));
}

// Return the substring after the first occurrence of `search`.
inline std::string after(std::string_view s, std::string_view search) {
    auto pos = s.find(search);
    return pos == std::string_view::npos ? "" : std::string(s.substr(pos + search.size()));
}

// Return the substring before the last occurrence of `search`.
inline std::string before_last(std::string_view s, std::string_view search) {
    auto pos = s.rfind(search);
    return pos == std::string_view::npos ? std::string(s) : std::string(s.substr(0, pos));
}

// Return the substring after the last occurrence of `search`.
inline std::string after_last(std::string_view s, std::string_view search) {
    auto pos = s.rfind(search);
    return pos == std::string_view::npos ? "" : std::string(s.substr(pos + search.size()));
}

// Extract substring between `from` and `to` (first occurrence of each).
inline std::string between(std::string_view s, std::string_view from, std::string_view to) {
    auto start_pos = s.find(from);
    if (start_pos == std::string_view::npos) return "";
    start_pos += from.size();
    auto end_pos = s.find(to, start_pos);
    if (end_pos == std::string_view::npos) return std::string(s.substr(start_pos));
    return std::string(s.substr(start_pos, end_pos - start_pos));
}

// Collapse multiple consecutive whitespace characters into a single space and trim.
inline std::string squish(std::string_view s) {
    std::string result;
    result.reserve(s.size());
    bool last_space = true; // trim leading
    for (unsigned char c : s) {
        if (std::isspace(c)) {
            if (!last_space) { result += ' '; last_space = true; }
        } else {
            result += static_cast<char>(c);
            last_space = false;
        }
    }
    // trim trailing space
    if (!result.empty() && result.back() == ' ') result.pop_back();
    return result;
}

// Reverse a string.
inline std::string reverse(std::string s) {
    std::reverse(s.begin(), s.end());
    return s;
}

// Swap uppercase and lowercase letters.
inline std::string swap_case(std::string s) {
    for (char &c : s) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (std::isupper(uc)) c = static_cast<char>(std::tolower(uc));
        else if (std::islower(uc)) c = static_cast<char>(std::toupper(uc));
    }
    return s;
}

// Mask part of a string with `mask_char`.
// Positive `index` starts from left; negative starts from right.
// `length` chars are masked; -1 means mask to end.
inline std::string mask(std::string s, char mask_char = '*',
                        std::ptrdiff_t index = 0, std::ptrdiff_t length = -1) {
    std::ptrdiff_t sz = static_cast<std::ptrdiff_t>(s.size());
    std::ptrdiff_t start = index < 0 ? std::max<std::ptrdiff_t>(0, sz + index) : index;
    std::ptrdiff_t end = (length < 0) ? sz : std::min(sz, start + length);
    for (std::ptrdiff_t i = start; i < end; ++i)
        s[static_cast<std::size_t>(i)] = mask_char;
    return s;
}

// Wrap `s` with `before` and `after`.
inline std::string wrap(std::string_view s, std::string_view before, std::string_view after = "") {
    return std::string(before) + std::string(s) + (after.empty() ? std::string(before) : std::string(after));
}

// Remove `before` prefix and `after` suffix if present.
inline std::string unwrap(std::string s, std::string_view before, std::string_view after = "") {
    if (after.empty()) after = before;
    if (s.starts_with(before)) s.erase(0, before.size());
    if (s.ends_with(after)) s.erase(s.size() - after.size());
    return s;
}

// Replace first occurrence of `search` with `replace`.
inline std::string replace_first(std::string_view search, std::string_view replace_with,
                                  std::string s) {
    auto pos = s.find(search);
    if (pos != std::string::npos) s.replace(pos, search.size(), replace_with);
    return s;
}

// Replace last occurrence of `search` with `replace`.
inline std::string replace_last(std::string_view search, std::string_view replace_with,
                                 std::string s) {
    auto pos = s.rfind(search);
    if (pos != std::string::npos) s.replace(pos, search.size(), replace_with);
    return s;
}

// Remove all occurrences of `search` from `s`.
inline std::string remove(std::string_view search, std::string s) {
    std::size_t pos = 0;
    while ((pos = s.find(search, pos)) != std::string::npos)
        s.erase(pos, search.size());
    return s;
}

// Return substring starting at `start`, optionally limited to `length` chars.
inline std::string substr(std::string_view s, std::ptrdiff_t start,
                           std::ptrdiff_t length = -1) {
    std::ptrdiff_t sz = static_cast<std::ptrdiff_t>(s.size());
    std::ptrdiff_t pos = start < 0 ? std::max<std::ptrdiff_t>(0, sz + start) : start;
    if (pos >= sz) return "";
    std::size_t len = (length < 0) ? std::string_view::npos
                                   : static_cast<std::size_t>(length);
    return std::string(s.substr(static_cast<std::size_t>(pos), len));
}

// Word-wrap: insert `brk` after at most `width` characters, breaking on spaces.
inline std::string word_wrap(std::string_view s, std::size_t width = 75,
                              std::string_view brk = "\n") {
    std::string result;
    result.reserve(s.size() + s.size() / width + 1);
    std::size_t col = 0;
    std::size_t i = 0;
    while (i < s.size()) {
        // Find next word
        std::size_t word_start = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        std::size_t word_len = i - word_start;
        if (!result.empty() && col + 1 + word_len > width) {
            result += brk;
            col = 0;
        } else if (!result.empty()) {
            result += ' ';
            col += 1;
        }
        result += s.substr(word_start, word_len);
        col += word_len;
        // Skip whitespace
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    return result;
}

// Convert to StudlyCase (PascalCase).
inline std::string studly(std::string_view s) {
    std::string result;
    bool cap_next = true;
    for (char c : s) {
        if (c == '_' || c == '-' || c == ' ') { cap_next = true; continue; }
        result += cap_next ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        cap_next = false;
    }
    return result;
}

// Simple English pluralization.
inline std::string plural(std::string_view s, int count = 2) {
    if (count == 1) return std::string(s);
    std::string word(s);
    if (word.empty()) return word;
    if (word.ends_with("y") && word.size() > 1 &&
        !std::string_view("aeiou").contains(word[word.size() - 2]))
        return word.substr(0, word.size() - 1) + "ies";
    if (word.ends_with("s") || word.ends_with("x") || word.ends_with("z") ||
        word.ends_with("ch") || word.ends_with("sh"))
        return word + "es";
    return word + "s";
}

// Simple English singularization.
inline std::string singular(std::string_view s) {
    std::string word(s);
    if (word.ends_with("ies") && word.size() > 3)
        return word.substr(0, word.size() - 3) + "y";
    if (word.ends_with("ses") || word.ends_with("xes") || word.ends_with("zes") ||
        word.ends_with("ches") || word.ends_with("shes"))
        return word.substr(0, word.size() - 2);
    if (word.ends_with("s") && !word.ends_with("ss") && word.size() > 1)
        return word.substr(0, word.size() - 1);
    return word;
}

// Check if string is ASCII only.
inline bool is_ascii(std::string_view s) {
    for (unsigned char c : s)
        if (c > 127) return false;
    return true;
}

// Generate a random alphanumeric string.
inline std::string random(std::size_t length = 16) {
    static const char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    std::string result;
    result.reserve(length);
#if __has_include(<openssl/rand.h>)
    std::vector<unsigned char> buf(length);
    RAND_bytes(buf.data(), static_cast<int>(length));
    for (std::size_t i = 0; i < length; ++i)
        result += chars[buf[i] % (sizeof(chars) - 1)];
#else
    for (std::size_t i = 0; i < length; ++i)
        result += chars[static_cast<std::size_t>(std::rand()) % (sizeof(chars) - 1)];
#endif
    return result;
}

// Generate a random password-like string.
inline std::string password(std::size_t length = 32) {
    static const char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!@#$%^&*()-_=+";
    std::string result;
    result.reserve(length);
#if __has_include(<openssl/rand.h>)
    std::vector<unsigned char> buf(length);
    RAND_bytes(buf.data(), static_cast<int>(length));
    for (std::size_t i = 0; i < length; ++i)
        result += chars[buf[i] % (sizeof(chars) - 1)];
#else
    for (std::size_t i = 0; i < length; ++i)
        result += chars[static_cast<std::size_t>(std::rand()) % (sizeof(chars) - 1)];
#endif
    return result;
}

// Excerpt: truncate around a phrase with surrounding context.
inline std::string excerpt(std::string_view text, std::string_view phrase,
                           std::size_t radius = 100, std::string_view omission = "...") {
    auto pos = text.find(phrase);
    if (pos == std::string_view::npos) return std::string(text.substr(0, radius * 2)) + std::string(omission);
    std::size_t start = (pos > radius) ? pos - radius : 0;
    std::size_t end = std::min(text.size(), pos + phrase.size() + radius);
    std::string result;
    if (start > 0) result += omission;
    result += text.substr(start, end - start);
    if (end < text.size()) result += omission;
    return result;
}

// Check if string is empty or contains only whitespace.
inline bool is_empty(std::string_view s) {
    return trim(std::string(s)).empty();
}

// Check if string is NOT empty (after trimming).
inline bool is_not_empty(std::string_view s) { return !is_empty(s); }

// Convert to ASCII by stripping non-ASCII bytes.
inline std::string ascii(std::string_view s) {
    std::string result;
    for (unsigned char c : s)
        if (c < 128) result += static_cast<char>(c);
    return result;
}

// Check if string matches a simple wildcard pattern (* = any chars).
inline bool is(std::string_view pattern, std::string_view value) {
    if (pattern == "*") return true;
    std::size_t pi = 0, vi = 0, star_pi = std::string_view::npos, star_vi = 0;
    while (vi < value.size()) {
        if (pi < pattern.size() && (pattern[pi] == value[vi] || pattern[pi] == '?')) {
            ++pi; ++vi;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            star_pi = pi++; star_vi = vi;
        } else if (star_pi != std::string_view::npos) {
            pi = star_pi + 1; vi = ++star_vi;
        } else { return false; }
    }
    while (pi < pattern.size() && pattern[pi] == '*') ++pi;
    return pi == pattern.size();
}

// Convert string to its length.
inline std::size_t length(std::string_view s) { return s.size(); }

// Check if two strings are equal (case-insensitive).
inline bool equals_ignore_case(std::string_view a, std::string_view b) {
    return lower(std::string(a)) == lower(std::string(b));
}

// lcfirst: lowercase first character.
inline std::string lcfirst(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
    return s;
}

// ucfirst: uppercase first character.
inline std::string ucfirst(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

// Convert to "Title Case" (like title(), but only first char of whole string).
inline std::string headline_to_slug(std::string_view s) {
    return slug(s);
}

// Check if string contains only digits.
inline bool is_numeric(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

// Check if string contains only alphabetic characters.
inline bool is_alpha(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isalpha(static_cast<unsigned char>(c))) return false;
    return true;
}

// Check if string contains only alphanumeric characters.
inline bool is_alpha_numeric(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isalnum(static_cast<unsigned char>(c))) return false;
    return true;
}

// Repeat string with a separator.
inline std::string repeat_with(std::string_view s, std::size_t times, std::string_view sep) {
    std::string result;
    for (std::size_t i = 0; i < times; ++i) {
        if (i > 0) result += sep;
        result += s;
    }
    return result;
}

// Convert newlines to <br> tags.
inline std::string nl2br(std::string s) {
    return replace_all("\n", "<br>\n", std::move(s));
}

// Convert markdown-style bold/italic to plain text (strip ** and * markers).
inline std::string strip_markdown(std::string s) {
    s = replace_all("**", "", std::move(s));
    s = replace_all("__", "", std::move(s));
    return s;
}

} // namespace caramel::str
