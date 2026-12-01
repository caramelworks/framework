#include <caramel/support/str.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
} // namespace

int main() {
    try {
        namespace s = caramel::str;

        // lower / upper
        require(s::lower("Hello World") == "hello world", "lower");
        require(s::upper("Hello World") == "HELLO WORLD", "upper");
        require(s::lower("") == "", "lower empty");

        // trim / ltrim / rtrim
        require(s::trim("  hello  ") == "hello", "trim");
        require(s::trim("") == "", "trim empty");
        require(s::trim("   ") == "", "trim all spaces");
        require(s::ltrim("  hi") == "hi", "ltrim");
        require(s::rtrim("hi  ") == "hi", "rtrim");

        // starts_with / ends_with / contains
        require(s::starts_with("hello", "he"), "starts_with");
        require(!s::starts_with("hello", "lo"), "starts_with false");
        require(s::starts_with("hello", ""), "starts_with empty prefix");
        require(s::ends_with("hello", "lo"), "ends_with");
        require(!s::ends_with("hello", "he"), "ends_with false");
        require(s::contains("hello world", "world"), "contains");
        require(!s::contains("hello", "xyz"), "contains false");

        // replace_all
        require(s::replace_all("aababc", "ab", "X") == "aXXc", "replace_all");
        require(s::replace_all("hello", "", "X") == "hello", "replace_all empty from");
        require(s::replace_all("hello", "z", "X") == "hello", "replace_all no match");

        // split
        {
            auto parts = s::split("a,b,c", ",");
            require(parts.size() == 3, "split count");
            require(parts[0] == "a" && parts[1] == "b" && parts[2] == "c", "split values");
        }
        {
            auto parts = s::split("", ",");
            require(parts.size() == 1 && parts[0] == "", "split empty string");
        }
        {
            auto parts = s::split("a", ",");
            require(parts.size() == 1 && parts[0] == "a", "split no delim");
        }
        {
            auto parts = s::split("a,,b", ",");
            require(parts.size() == 3 && parts[1] == "", "split empty token");
        }

        // join
        require(s::join({"a", "b", "c"}, "-") == "a-b-c", "join");
        require(s::join({}, "-") == "", "join empty");
        require(s::join({"x"}, "-") == "x", "join single");

        // snake_case
        require(s::snake_case("CamelCase") == "camel_case", "snake_case CamelCase");
        require(s::snake_case("camelCase") == "camel_case", "snake_case camelCase");
        require(s::snake_case("HTTPSRequest") == "httpsrequest", "snake_case all-caps acronym");
        require(s::snake_case("MyHTTPRequest") == "my_httprequest", "snake_case mixed acronym");
        require(s::snake_case("") == "", "snake_case empty");
        require(s::snake_case("hello") == "hello", "snake_case already lower");

        // camel_case
        require(s::camel_case("snake_case") == "SnakeCase", "camel_case");
        require(s::camel_case("hello") == "Hello", "camel_case single word");
        require(s::camel_case("") == "", "camel_case empty");

        // lower_camel_case
        require(s::lower_camel_case("snake_case") == "snakeCase", "lower_camel_case");

        // count
        require(s::count("ababab", "ab") == 3, "count occurrences");
        require(s::count("hello", "z") == 0, "count no match");
        require(s::count("hello", "") == 0, "count empty needle");

        // repeat
        require(s::repeat("ab", 3) == "ababab", "repeat");
        require(s::repeat("x", 0) == "", "repeat zero");

        // ---- New helpers (2026-12-01) ---

        // slug
        require(s::slug("Hello World!") == "hello-world", "slug basic");
        require(s::slug("  Foo  Bar  ") == "foo-bar", "slug trim spaces");
        require(s::slug("C++ Framework") == "c-framework", "slug special chars");
        require(s::slug("hello-world", "_") == "hello_world", "slug custom sep");

        // kebab
        require(s::kebab("snake_case") == "snake-case", "kebab");
        require(s::kebab("hello") == "hello", "kebab no underscore");

        // title
        require(s::title("hello world") == "Hello World", "title");
        require(s::title("the quick brown fox") == "The Quick Brown Fox", "title multi");

        // headline
        require(s::headline("snake_case_string") == "Snake Case String", "headline snake");

        // limit
        require(s::limit("Hello World", 5) == "Hello...", "limit truncated");
        require(s::limit("Hi", 5) == "Hi", "limit not truncated");
        require(s::limit("Hello World", 5, "!") == "Hello!", "limit custom end");

        // words
        require(s::words("one two three four five", 3) == "one two three...", "words truncated");
        require(s::words("one two", 5) == "one two", "words not truncated");

        // word_count
        require(s::word_count("hello world") == 2, "word_count");
        require(s::word_count("  one  two  three  ") == 3, "word_count with spaces");

        // pad_left / pad_right / pad_both
        require(s::pad_left("5", 3, '0') == "005", "pad_left");
        require(s::pad_right("hi", 5) == "hi   ", "pad_right");
        require(s::pad_both("x", 5) == "  x  ", "pad_both");

        // start / finish
        require(s::start("/path", "/") == "/path", "start already starts");
        require(s::start("path", "/") == "/path", "start prefix added");
        require(s::finish("path", "/") == "path/", "finish suffix added");
        require(s::finish("path/", "/") == "path/", "finish already ends");

        // before / after / before_last / after_last
        require(s::before("hello world", " ") == "hello", "before");
        require(s::after("hello world", " ") == "world", "after");
        require(s::before("a/b/c", "/") == "a", "before first");
        require(s::before_last("a/b/c", "/") == "a/b", "before_last");
        require(s::after_last("a/b/c", "/") == "c", "after_last");

        // between
        require(s::between("[hello]", "[", "]") == "hello", "between");
        require(s::between("no match", "[", "]") == "", "between no match");

        // squish
        require(s::squish("  hello   world  ") == "hello world", "squish");
        require(s::squish("") == "", "squish empty");

        // reverse
        require(s::reverse("hello") == "olleh", "reverse");
        require(s::reverse("") == "", "reverse empty");

        // swap_case
        require(s::swap_case("Hello World") == "hELLO wORLD", "swap_case");

        // mask
        require(s::mask("1234567890", '*', 4) == "1234******", "mask from index");
        require(s::mask("hello", '#', 1, 3) == "h###o", "mask length");

        // wrap / unwrap
        require(s::wrap("hello", "\"") == "\"hello\"", "wrap same");
        require(s::wrap("content", "<p>", "</p>") == "<p>content</p>", "wrap pair");
        require(s::unwrap("\"hello\"", "\"") == "hello", "unwrap");

        // replace_first / replace_last
        require(s::replace_first("x", "y", "xoxo") == "yoxo", "replace_first");
        require(s::replace_last("x", "y", "xoxo") == "xoyo", "replace_last");

        // remove
        require(s::remove("x", "xoxo") == "oo", "remove");

        // substr
        require(s::substr("hello world", 6) == "world", "substr from index");
        require(s::substr("hello world", 0, 5) == "hello", "substr with length");

        // word_wrap
        auto wrapped = s::word_wrap("one two three four five", 10);
        require(wrapped.find('\n') != std::string::npos, "word_wrap inserts break");

        std::cout << "support.str: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
