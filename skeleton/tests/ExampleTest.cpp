// tests/ExampleTest.cpp — example test for a Caramel application
// Run with: caramel test
// Add more tests with: caramel make:test <FeatureName>Test
#include <caramel/testing/http.hpp>
#include <iostream>

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// HTTP tests: use TestRouter to dispatch requests in-process
// ---------------------------------------------------------------------------

static void test_home_page() {
    std::cout << "--- Home page ---\n";
    caramel::testing::TestRouter router;
    router.get("/", [](const caramel::Request &) {
        return caramel::Response::ok("Welcome to Caramel!");
    });
    auto resp = router.call("GET", "/");
    resp.assert_ok();
    resp.assert_see("Welcome");
    require(resp.status() == 200, "home page returns 200");
}

static void test_not_found() {
    std::cout << "--- Not found ---\n";
    caramel::testing::TestRouter router;
    auto resp = router.call("GET", "/missing");
    require(resp.status() == 404, "unknown route returns 404");
}

int main() {
    test_home_page();
    test_not_found();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
