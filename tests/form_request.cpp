// tests/form_request.cpp — unit tests for FormRequest
#include <caramel/validation/form_request.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Concrete form request subclasses used in tests
// ---------------------------------------------------------------------------

struct StoreUserRequest : FormRequest {
    using FormRequest::FormRequest;
    Rules rules() const override {
        return {
            {"name",  {"required", "string", "max:100"}},
            {"email", {"required", "email"}},
            {"age",   {"required", "integer", "min:18"}},
        };
    }
    bool authorize() const override { return true; }
};

struct UnauthorizedRequest : FormRequest {
    using FormRequest::FormRequest;
    Rules rules() const override { return {}; }
    bool authorize() const override { return false; }
};

struct LoginRequest : FormRequest {
    using FormRequest::FormRequest;
    Rules rules() const override {
        return {
            {"email",    {"required", "email"}},
            {"password", {"required", "min:8"}},
        };
    }
};

// ---------------------------------------------------------------------------

static void test_valid_input() {
    std::cout << "--- FormRequest valid input ---\n";
    StoreUserRequest req({{"name","Alice"},{"email","alice@example.com"},{"age","25"}});
    require(req.passes(), "passes() true for valid");
    require(!req.fails(), "fails() false for valid");
    auto input = req.validate(); // should not throw
    require(input.count("name") > 0,  "name in validated");
    require(input.count("email") > 0, "email in validated");
}

static void test_invalid_input() {
    std::cout << "--- FormRequest invalid input ---\n";
    StoreUserRequest req({{"name",""},{"email","not-an-email"},{"age","15"}});
    require(req.fails(),   "fails() true for invalid");
    require(!req.passes(), "passes() false for invalid");

    bool threw = false;
    try { req.validate(); }
    catch (const ValidationException &e) {
        threw = true;
        require(!e.errors().empty(), "errors not empty");
        require(e.errors().has("email"), "email error present");
    }
    require(threw, "validate() throws on failure");
}

static void test_authorization_failure() {
    std::cout << "--- FormRequest authorize=false ---\n";
    UnauthorizedRequest req({{"x","1"}});
    bool threw = false;
    try { req.validate(); }
    catch (const AuthorizationException &) { threw = true; }
    require(threw,       "AuthorizationException thrown");
    require(!req.passes(), "passes() false when unauthorized");
}

static void test_input_access() {
    std::cout << "--- FormRequest input helpers ---\n";
    LoginRequest req({{"email","bob@test.com"},{"password","secret123"}});
    require(req.has("email"),                     "has(email)");
    require(!req.has("missing"),                  "!has(missing)");
    require(req.input("email") == "bob@test.com", "input(email)");
    require(req.input("x", "def") == "def",       "input default");
}

static void test_only_except() {
    std::cout << "--- FormRequest only/except ---\n";
    LoginRequest req({{"email","bob@test.com"},{"password","secret123"},{"extra","x"}});
    auto only = req.only({"email", "password"});
    require(only.size() == 2,            "only: 2 keys");
    require(only.count("email") > 0,     "only: email present");
    require(only.count("extra") == 0,    "only: extra absent");

    auto ex = req.except({"password"});
    require(ex.count("password") == 0,   "except: password removed");
    require(ex.count("email") > 0,       "except: email remains");
}

static void test_merge() {
    std::cout << "--- FormRequest merge ---\n";
    LoginRequest req({{"email","a@b.com"},{"password","12345678"}});
    req.merge({{"extra","injected"}});
    require(req.has("extra"),              "merged key present");
    require(req.input("extra")=="injected","merged value correct");
}

static void test_safe_validate() {
    std::cout << "--- FormRequest safe_validate ---\n";
    StoreUserRequest req({{"name","Alice"},{"email","bad"},{"age","30"}});
    auto result = req.safe_validate();
    require(!result.passes, "safe_validate: passes=false");
    require(result.errors.has("email"), "safe_validate: email error");
}

static void test_missing_required() {
    std::cout << "--- FormRequest missing required field ---\n";
    StoreUserRequest req({{"name","Bob"}});  // no email, no age
    auto result = req.safe_validate();
    require(!result.passes, "fails without required fields");
    require(result.errors.has("email"), "email error reported");
    require(result.errors.has("age"),   "age error reported");
}

int main() {
    test_valid_input();
    test_invalid_input();
    test_authorization_failure();
    test_input_access();
    test_only_except();
    test_merge();
    test_safe_validate();
    test_missing_required();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
