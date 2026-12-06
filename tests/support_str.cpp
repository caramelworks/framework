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

        // startsWith / endsWith / contains
        require(s::startsWith("hello", "he"), "startsWith");
        require(!s::startsWith("hello", "lo"), "startsWith false");
        require(s::startsWith("hello", ""), "startsWith empty prefix");
        require(s::endsWith("hello", "lo"), "endsWith");
        require(!s::endsWith("hello", "he"), "endsWith false");
        require(s::contains("hello world", "world"), "contains");
        require(!s::contains("hello", "xyz"), "contains false");

        // replaceAll
        require(s::replaceAll("aababc", "ab", "X") == "aXXc", "replaceAll");
        require(s::replaceAll("hello", "", "X") == "hello", "replaceAll empty from");
        require(s::replaceAll("hello", "z", "X") == "hello", "replaceAll no match");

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

        // snakeCase
        require(s::snakeCase("CamelCase") == "camel_case", "snakeCase CamelCase");
        require(s::snakeCase("camelCase") == "camel_case", "snakeCase camelCase");
        require(s::snakeCase("HTTPSRequest") == "httpsrequest", "snakeCase all-caps acronym");
        require(s::snakeCase("MyHTTPRequest") == "my_httprequest", "snakeCase mixed acronym");
        require(s::snakeCase("") == "", "snakeCase empty");
        require(s::snakeCase("hello") == "hello", "snakeCase already lower");

        // camelCase
        require(s::camelCase("snake_case") == "SnakeCase", "camelCase");
        require(s::camelCase("hello") == "Hello", "camelCase single word");
        require(s::camelCase("") == "", "camelCase empty");

        // lowerCamelCase
        require(s::lowerCamelCase("snake_case") == "snakeCase", "lowerCamelCase");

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

        // wordCount
        require(s::wordCount("hello world") == 2, "wordCount");
        require(s::wordCount("  one  two  three  ") == 3, "wordCount with spaces");

        // padLeft / padRight / padBoth
        require(s::padLeft("5", 3, '0') == "005", "padLeft");
        require(s::padRight("hi", 5) == "hi   ", "padRight");
        require(s::padBoth("x", 5) == "  x  ", "padBoth");

        // start / finish
        require(s::start("/path", "/") == "/path", "start already starts");
        require(s::start("path", "/") == "/path", "start prefix added");
        require(s::finish("path", "/") == "path/", "finish suffix added");
        require(s::finish("path/", "/") == "path/", "finish already ends");

        // before / after / beforeLast / afterLast
        require(s::before("hello world", " ") == "hello", "before");
        require(s::after("hello world", " ") == "world", "after");
        require(s::before("a/b/c", "/") == "a", "before first");
        require(s::beforeLast("a/b/c", "/") == "a/b", "beforeLast");
        require(s::afterLast("a/b/c", "/") == "c", "afterLast");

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

        // wordWrap
        auto wrapped = s::wordWrap("one two three four five", 10);
        require(wrapped.find('\n') != std::string::npos, "wordWrap inserts break");

        std::cout << "support.str: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
