#include <caramel/support/number.hpp>
#include <iostream>
#include <string>

using caramel::Number;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void test_format() {
    std::cout << "--- Number::format ---\n";
    require(Number::format(1234567.891, 2) == "1,234,567.89", "format 1234567.891,2");
    require(Number::format(0.0)            == "0",            "format 0");
    require(Number::format(1000.0)         == "1,000",        "format 1000");
    require(Number::format(-9999.0, 1)     == "-9,999.0",     "format negative");
    require(Number::format(42.0, 2)        == "42.00",        "format 42.00");
    require(Number::format(1234.5, 0, '.', ',') == "1,235",   "format rounded");
    // Custom separators: European style
    require(Number::format(1234.5, 2, ',', '.') == "1.234,50","format eu style");
}

static void test_currency() {
    std::cout << "--- Number::currency ---\n";
    require(Number::currency(1234.56)             == "$1,234.56", "currency USD");
    require(Number::currency(0.0)                 == "$0.00",     "currency 0");
    require(Number::currency(99.9, "€", 2)        == "€99.90",    "currency EUR");
}

static void test_percentage() {
    std::cout << "--- Number::percentage ---\n";
    require(Number::percentage(42.5, 1) == "42.5%", "percentage 42.5");
    require(Number::percentage(100.0)   == "100%",  "percentage 100");
    require(Number::percentage(0.0)     == "0%",    "percentage 0");
}

static void test_file_size() {
    std::cout << "--- Number::file_size ---\n";
    require(Number::file_size(0)             == "0 B",    "file_size 0");
    require(Number::file_size(512)           == "512 B",  "file_size 512 B");
    require(Number::file_size(1024)          == "1.00 KB","file_size 1 KB");
    require(Number::file_size(1024*1024)     == "1.00 MB","file_size 1 MB");
    require(Number::file_size(-512)          == "-512 B", "file_size negative");
}

static void test_abbreviate() {
    std::cout << "--- Number::abbreviate ---\n";
    require(Number::abbreviate(999)           == "999",   "abbreviate < 1000");
    require(Number::abbreviate(1500)          == "1.5K",  "abbreviate 1.5K");
    require(Number::abbreviate(1500000)       == "1.5M",  "abbreviate 1.5M");
    require(Number::abbreviate(2500000000.0)  == "2.5B",  "abbreviate 2.5B");
}

static void test_ordinal() {
    std::cout << "--- Number::ordinal ---\n";
    require(Number::ordinal(1)   == "1st",  "ordinal 1");
    require(Number::ordinal(2)   == "2nd",  "ordinal 2");
    require(Number::ordinal(3)   == "3rd",  "ordinal 3");
    require(Number::ordinal(4)   == "4th",  "ordinal 4");
    require(Number::ordinal(11)  == "11th", "ordinal 11");
    require(Number::ordinal(12)  == "12th", "ordinal 12");
    require(Number::ordinal(13)  == "13th", "ordinal 13");
    require(Number::ordinal(21)  == "21st", "ordinal 21");
    require(Number::ordinal(22)  == "22nd", "ordinal 22");
    require(Number::ordinal(100) == "100th","ordinal 100");
}

static void test_spell() {
    std::cout << "--- Number::spell ---\n";
    require(Number::spell(0)   == "zero",  "spell 0");
    require(Number::spell(1)   == "one",   "spell 1");
    require(Number::spell(10)  == "ten",   "spell 10");
    require(Number::spell(20)  == "twenty","spell 20");
    require(Number::spell(21)  == "21",    "spell 21 fallback");
}

static void test_clamp() {
    std::cout << "--- Number::clamp ---\n";
    require(Number::clamp(5.0, 0.0, 10.0) == 5.0,  "clamp in range");
    require(Number::clamp(-1.0, 0.0, 10.0) == 0.0, "clamp below min");
    require(Number::clamp(11.0, 0.0, 10.0) == 10.0,"clamp above max");
}

static void test_parse() {
    std::cout << "--- Number::parse ---\n";
    auto v1 = Number::parse("3.14");
    require(v1.has_value() && *v1 > 3.13 && *v1 < 3.15, "parse 3.14");

    auto v2 = Number::parse("42");
    require(v2.has_value() && *v2 == 42.0, "parse 42");

    require(!Number::parse("").has_value(),       "parse empty → nullopt");
    require(!Number::parse("abc").has_value(),     "parse non-number → nullopt");
    require(!Number::parse("1abc").has_value(),    "parse partial → nullopt");
}

int main() {
    test_format();
    test_currency();
    test_percentage();
    test_file_size();
    test_abbreviate();
    test_ordinal();
    test_spell();
    test_clamp();
    test_parse();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
