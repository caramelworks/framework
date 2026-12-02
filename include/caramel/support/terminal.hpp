#pragma once
// caramel/support/terminal.hpp — ANSI terminal color utilities
#include <cstdlib>
#include <string>
#include <string_view>
#ifdef _WIN32
#include <io.h>
#define CARAMEL_ISATTY _isatty
#define CARAMEL_FILENO _fileno
#else
#include <unistd.h>
#define CARAMEL_ISATTY isatty
#define CARAMEL_FILENO fileno
#endif

namespace caramel::term {

// Returns true if stdout supports ANSI colors.
inline bool supports_color() {
    static const bool result = [] {
        if (std::getenv("NO_COLOR")) return false;
        if (!CARAMEL_ISATTY(CARAMEL_FILENO(stdout))) return false;
        const char *term = std::getenv("TERM");
        if (term && std::string_view(term) == "dumb") return false;
        return true;
    }();
    return result;
}

// --- Raw ANSI codes --------------------------------------------------------
namespace detail {
inline std::string wrap(std::string_view code, std::string_view text) {
    if (!supports_color()) return std::string(text);
    std::string out;
    out.reserve(code.size() + text.size() + 4);
    out += "\033[";
    out += code;
    out += 'm';
    out += text;
    out += "\033[0m";
    return out;
}
} // namespace detail

// --- Foreground colors -----------------------------------------------------
inline std::string green(std::string_view t)   { return detail::wrap("32", t); }
inline std::string red(std::string_view t)     { return detail::wrap("31", t); }
inline std::string yellow(std::string_view t)  { return detail::wrap("33", t); }
inline std::string cyan(std::string_view t)    { return detail::wrap("36", t); }
inline std::string white(std::string_view t)   { return detail::wrap("37", t); }
inline std::string gray(std::string_view t)    { return detail::wrap("90", t); }

// --- Styles ----------------------------------------------------------------
inline std::string bold(std::string_view t)    { return detail::wrap("1", t); }
inline std::string dim(std::string_view t)     { return detail::wrap("2", t); }

// --- Background badges (Artisan-style labels) ------------------------------
inline std::string bg_green(std::string_view t)  { return detail::wrap("42;97", t); }  // green bg, white text
inline std::string bg_red(std::string_view t)    { return detail::wrap("41;97", t); }  // red bg, white text
inline std::string bg_yellow(std::string_view t) { return detail::wrap("43;30", t); }  // yellow bg, black text
inline std::string bg_cyan(std::string_view t)   { return detail::wrap("46;97", t); }  // cyan bg, white text
inline std::string bg_blue(std::string_view t)   { return detail::wrap("44;97", t); }  // blue bg, white text

} // namespace caramel::term
