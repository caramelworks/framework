#pragma once
#include <algorithm>
#include <cctype>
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

} // namespace caramel::str
