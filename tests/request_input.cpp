/// tests/request_input.cpp — unit tests for Request::input(), filled(), all_input(), validate()
#include <caramel/http.hpp>
#include <caramel/validation/validator.hpp>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static Request make_json(const std::string &body) {
    Request r;
    r.method = "POST";
    r.path = "/";
    r.body = body;
    r.headers["content-type"] = "application/json";
    return r;
}

static Request make_form(const std::string &body) {
    Request r;
    r.method = "POST";
    r.path = "/";
    r.body = body;
    r.headers["content-type"] = "application/x-www-form-urlencoded";
    return r;
}

static void test_json_input() {
    std::cout << "\n[Request::input — JSON body]\n";
    auto r = make_json(R"({"name":"Alice","age":30,"active":true})");
    require(r.input("name") == "Alice",        "JSON string field");
    require(r.input("age") == "30",            "JSON integer field");
    require(r.input("active") == "true",       "JSON bool field");
    require(r.input("missing", "default") == "default", "missing key returns default");
    require(!r.input_opt("missing").has_value(), "missing key returns nullopt");
}

static void test_json_null_field() {
    std::cout << "\n[Request::input — JSON null field]\n";
    auto r = make_json(R"({"empty":null})");
    require(r.input("empty") == "",   "null field returns empty string");
    require(!r.filled("empty"),       "null field is not filled");
}

static void test_json_filled() {
    std::cout << "\n[Request::input — filled()]\n";
    auto r = make_json(R"({"name":"Bob","empty":""})");
    require(r.filled("name"),    "non-empty field is filled");
    require(!r.filled("empty"),  "empty string is not filled");
    require(!r.filled("gone"),   "absent key is not filled");
}

static void test_form_input() {
    std::cout << "\n[Request::input — form-encoded body]\n";
    auto r = make_form("username=alice&password=secret123&remember=1");
    require(r.input("username") == "alice",        "form string field");
    require(r.input("password") == "secret123",    "form password field");
    require(r.input("remember") == "1",            "form flag field");
    require(r.input("missing", "x") == "x",        "missing form key returns default");
}

static void test_form_url_encoding() {
    std::cout << "\n[Request::input — URL percent-decoding]\n";
    auto r = make_form("city=New+York&code=100%25&path=%2Fhome");
    require(r.input("city") == "New York",   "plus decoded as space");
    require(r.input("code") == "100%",       "percent-encoded percent");
    require(r.input("path") == "/home",      "percent-encoded slash");
}

static void test_all_input_json() {
    std::cout << "\n[Request::all_input — JSON]\n";
    auto r = make_json(R"({"a":"1","b":"2"})");
    auto m = r.all_input();
    require(m.size() == 2,      "all_input returns all fields");
    require(m.at("a") == "1",   "all_input field a");
    require(m.at("b") == "2",   "all_input field b");
}

static void test_all_input_form() {
    std::cout << "\n[Request::all_input — form]\n";
    auto r = make_form("x=10&y=20");
    auto m = r.all_input();
    require(m.size() == 2,      "all_input returns all form fields");
    require(m.at("x") == "10",  "all_input form field x");
    require(m.at("y") == "20",  "all_input form field y");
}

static void test_no_body() {
    std::cout << "\n[Request::input — no content-type]\n";
    Request r;
    r.method = "GET";
    r.path = "/";
    require(r.input("key", "dfl") == "dfl",  "no body returns default");
    require(r.all_input().empty(),            "all_input empty without body");
}

static void test_only_except() {
    std::cout << "\n[Request::only / except / has_any / has_all]\n";
    auto r = make_json(R"({"a":"1","b":"2","c":"3"})");
    auto o = r.only({"a", "c"});
    require(o.size() == 2,      "only() returns specified keys");
    require(o.at("a") == "1",   "only() key a");
    require(o.count("b") == 0,  "only() excludes b");

    auto e = r.except({"b"});
    require(e.size() == 2,      "except() removes key b");
    require(e.count("b") == 0,  "except() b absent");
    require(e.at("a") == "1",   "except() keeps a");

    require(r.has_any({"b", "z"}),   "has_any true if any present");
    require(!r.has_any({"x", "y"}),  "has_any false if none present");
    require(r.has_all({"a", "b"}),   "has_all true if all present");
    require(!r.has_all({"a", "z"}),  "has_all false if one missing");
}

static void test_validate_pass() {
    std::cout << "\n[Request::validate — passes]\n";
    auto r = make_json(R"({"name":"Alice","email":"alice@example.com"})");
    auto data = r.validate({{"name", {"required"}}, {"email", {"required"}}});
    require(data.at("name") == "Alice",              "validate returns name");
    require(data.at("email") == "alice@example.com", "validate returns email");
}

static void test_validate_fail_throws() {
    std::cout << "\n[Request::validate — throws on failure]\n";
    auto r = make_json(R"({"name":""})");
    bool threw = false;
    try {
        r.validate({{"name", {"required"}}, {"email", {"required"}}});
    } catch (const caramel::ValidationException &) {
        threw = true;
    }
    require(threw, "validate() throws ValidationException on failure");
}

static void test_validate_form() {
    std::cout << "\n[Request::validate — form-encoded body]\n";
    auto r = make_form("age=25&active=1");
    auto data = r.validate({{"age", {"required", "integer"}},
                            {"active", {"required"}}});
    require(data.at("age") == "25",    "validate form integer field");
    require(data.at("active") == "1",  "validate form flag field");
}

int main() {
    std::cout << "=== Request::input / filled / all_input / validate ===\n";
    test_json_input();
    test_json_null_field();
    test_json_filled();
    test_form_input();
    test_form_url_encoding();
    test_all_input_json();
    test_all_input_form();
    test_no_body();
    test_only_except();
    test_validate_pass();
    test_validate_fail_throws();
    test_validate_form();
    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
