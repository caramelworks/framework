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

        std::cout << "support.str: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
