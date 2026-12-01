#pragma once
// caramel/support/number.hpp — Numeric formatting helpers (Laravel Number-inspired)
//
// All helpers live in caramel::Number as static methods.
//
// API:
//   Number::format(value, decimals, dec_point, thousands_sep)
//   Number::currency(value, in, locale)
//   Number::percentage(value, decimals)
//   Number::file_size(bytes, decimals)
//   Number::abbreviate(value, decimals, threshold)
//   Number::ordinal(n)   — "1st", "2nd", "3rd", "4th"...
//   Number::spell(n)     — "one", "two", ... "twenty" (1-20)
//   Number::clamp(value, min, max)
//   Number::parse(str)   — safe parse with pos == str.size() check

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace caramel {

class Number {
  public:
    // Format a number with decimal and thousands separators.
    // format(1234567.891, 2) → "1,234,567.89"
    static std::string format(double value, int decimals = 0,
                               char dec_point = '.', char thousands_sep = ',') {
        // Round to decimals
        double factor = std::pow(10.0, decimals);
        double rounded = std::round(std::abs(value) * factor) / factor;
        bool negative = value < 0.0;

        // Split into integer and fractional parts
        int64_t int_part = static_cast<int64_t>(rounded);
        double frac = rounded - static_cast<double>(int_part);

        // Format integer part with thousands separator
        std::string int_str = std::to_string(int_part);
        std::string with_sep;
        int count = 0;
        for (auto it = int_str.rbegin(); it != int_str.rend(); ++it) {
            if (count && count % 3 == 0) with_sep.insert(with_sep.begin(), thousands_sep);
            with_sep.insert(with_sep.begin(), *it);
            ++count;
        }

        std::string result = (negative ? "-" : "") + with_sep;
        if (decimals > 0) {
            // Build fractional part
            std::string frac_str = std::to_string(static_cast<int64_t>(
                std::round(frac * factor)));
            while (static_cast<int>(frac_str.size()) < decimals)
                frac_str.insert(frac_str.begin(), '0');
            if (static_cast<int>(frac_str.size()) > decimals)
                frac_str = frac_str.substr(0, decimals);
            result += dec_point + frac_str;
        }
        return result;
    }

    // Format as currency: "$1,234.56"
    static std::string currency(double value, const std::string &symbol = "$",
                                 int decimals = 2) {
        return symbol + format(value, decimals);
    }

    // Format as percentage: "42.5%"
    static std::string percentage(double value, int decimals = 0) {
        return format(value, decimals) + "%";
    }

    // Human-readable file size: bytes → "1.5 KB", "2.3 MB", etc.
    static std::string file_size(int64_t bytes, int decimals = 2) {
        if (bytes < 0) return "-" + file_size(-bytes, decimals);
        static constexpr const char *units[] = {"B","KB","MB","GB","TB","PB","EB"};
        static constexpr int num_units = 7;
        double val = static_cast<double>(bytes);
        int idx = 0;
        while (val >= 1024.0 && idx < num_units - 1) {
            val /= 1024.0;
            ++idx;
        }
        return format(val, idx == 0 ? 0 : decimals) + " " + units[idx];
    }

    // Abbreviate large numbers: 1500 → "1.5K", 1500000 → "1.5M"
    static std::string abbreviate(double value, int decimals = 1,
                                   double threshold = 1000.0) {
        if (std::abs(value) < threshold) return format(value, 0);
        static constexpr const char *suffix[] = {"", "K", "M", "B", "T"};
        static constexpr int num_suffix = 5;
        double val = value;
        int idx = 0;
        while (std::abs(val) >= 1000.0 && idx < num_suffix - 1) {
            val /= 1000.0;
            ++idx;
        }
        return format(val, decimals) + suffix[idx];
    }

    // English ordinal suffix: 1 → "1st", 2 → "2nd", 3 → "3rd", 4 → "4th"...
    static std::string ordinal(int64_t n) {
        int64_t abs_n = std::abs(n);
        int64_t mod100 = abs_n % 100;
        int64_t mod10  = abs_n % 10;
        std::string suf;
        if (mod100 >= 11 && mod100 <= 13) {
            suf = "th";
        } else if (mod10 == 1) {
            suf = "st";
        } else if (mod10 == 2) {
            suf = "nd";
        } else if (mod10 == 3) {
            suf = "rd";
        } else {
            suf = "th";
        }
        return std::to_string(n) + suf;
    }

    // Spell out integers 0-20 in English.
    static std::string spell(int64_t n) {
        static constexpr const char *words[] = {
            "zero","one","two","three","four","five","six","seven","eight","nine",
            "ten","eleven","twelve","thirteen","fourteen","fifteen","sixteen",
            "seventeen","eighteen","nineteen","twenty"
        };
        if (n >= 0 && n <= 20) return words[n];
        return std::to_string(n); // fallback for out-of-range
    }

    // Clamp a value between min and max.
    static double clamp(double value, double min_val, double max_val) {
        return std::max(min_val, std::min(max_val, value));
    }

    // Safe parse: returns nullopt if the string is not a valid number.
    static std::optional<double> parse(const std::string &s) {
        if (s.empty()) return std::nullopt;
        try {
            std::size_t pos;
            double val = std::stod(s, &pos);
            if (pos == s.size()) return val;
        } catch (...) {}
        return std::nullopt;
    }
};

} // namespace caramel
