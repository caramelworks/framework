// tests/http_testing.cpp — unit tests for HTTP testing helpers
#include <caramel/testing/http.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;
using namespace caramel::testing;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void assert_no_throw(std::function<void()> fn, const char *msg) {
    bool threw = false;
    try { fn(); } catch (...) { threw = true; }
    require(!threw, msg);
}
static void assert_throws(std::function<void()> fn, const char *msg) {
    bool threw = false;
    try { fn(); } catch (...) { threw = true; }
    require(threw, msg);
}

// ---------------------------------------------------------------------------

static void test_basic_get() {
    std::cout << "--- TestRouter basic GET ---\n";
    TestRouter router;
    router.get("/hello", [](const Request &) { return Response::text("world"); });

    auto r = router.get("/hello");
    require(r.status() == 200, "status 200");
    require(r.body() == "world", "body is 'world'");
}

static void test_404() {
    std::cout << "--- TestRouter 404 ---\n";
    TestRouter router;
    auto r = router.get("/missing");
    require(r.status() == 404, "status 404 for unmatched route");
}

static void test_route_params() {
    std::cout << "--- TestRouter route params ---\n";
    TestRouter router;
    router.get("/users/:id", [](const Request &req) {
        return Response::json("{\"id\":\"" + req.param("id") + "\"}");
    });
    auto r = router.get("/users/42");
    r.assert_ok().assert_json_contains("\"id\":\"42\"");
}

static void test_nested_params() {
    std::cout << "--- TestRouter nested params ---\n";
    TestRouter router;
    router.get("/users/:user_id/posts/:post_id", [](const Request &req) {
        return Response::text(req.param("user_id") + ":" + req.param("post_id"));
    });
    auto r = router.get("/users/5/posts/99");
    r.assert_ok().assert_see("5:99");
}

static void test_post_body() {
    std::cout << "--- TestRouter POST body ---\n";
    TestRouter router;
    router.post("/echo", [](const Request &req) {
        return Response::text(req.body);
    });
    auto r = router.post("/echo", "hello-body");
    r.assert_ok().assert_exact("hello-body");
}

static void test_query_string() {
    std::cout << "--- TestRouter query string ---\n";
    TestRouter router;
    router.get("/search", [](const Request &req) {
        return Response::text(req.query_param("q"));
    });
    auto r = router.get("/search?q=cats");
    r.assert_ok().assert_see("cats");
}

static void test_middleware() {
    std::cout << "--- TestRouter middleware ---\n";
    TestRouter router;
    std::vector<std::string> trace;

    router.use([&trace](const Request &, Application::Next next) -> Response {
        trace.push_back("before");
        auto r = next();
        trace.push_back("after");
        return r;
    });

    router.get("/x", [](const Request &) { return Response::text("ok"); });
    auto r = router.get("/x");
    r.assert_ok();
    require(trace.size() == 2, "middleware trace has 2 entries");
    require(trace[0] == "before" && trace[1] == "after", "middleware order correct");
}

static void test_method_routing() {
    std::cout << "--- TestRouter verb routing ---\n";
    TestRouter router;
    router.get("/r",    [](const Request &) { return Response::text("GET"); });
    router.post("/r",   [](const Request &) { return Response::text("POST"); });
    router.put("/r",    [](const Request &) { return Response::text("PUT"); });
    router.delete_("/r",[](const Request &) { return Response::text("DELETE"); });

    router.call("GET",    "/r").assert_ok().assert_exact("GET");
    router.call("POST",   "/r").assert_ok().assert_exact("POST");
    router.call("PUT",    "/r").assert_ok().assert_exact("PUT");
    router.call("DELETE", "/r").assert_ok().assert_exact("DELETE");

    // wrong verb → 404
    router.call("PATCH", "/r").assert_not_found();
}

static void test_assert_ok() {
    std::cout << "--- TestResponse assert_ok ---\n";
    TestRouter router;
    router.get("/ok",  [](const Request &) { return Response::text("ok"); });
    router.get("/not", [](const Request &) { return Response{"", 500, "text/plain", {}}; });

    assert_no_throw([&]{ router.get("/ok").assert_ok(); }, "assert_ok passes on 200");
    assert_throws([&]{ router.get("/not").assert_ok(); }, "assert_ok throws on 500");
}

static void test_assert_see_dont_see() {
    std::cout << "--- TestResponse assert_see/dont_see ---\n";
    TestRouter router;
    router.get("/body", [](const Request &) { return Response::text("hello world"); });

    auto r = router.get("/body");
    assert_no_throw([&]{ r.assert_see("hello"); }, "assert_see passes");
    assert_throws([&]{ r.assert_see("missing"); }, "assert_see throws on missing");
    assert_no_throw([&]{ r.assert_dont_see("missing"); }, "assert_dont_see passes");
    assert_throws([&]{ r.assert_dont_see("hello"); }, "assert_dont_see throws on found");
}

static void test_assert_json() {
    std::cout << "--- TestResponse assert_json ---\n";
    TestRouter router;
    router.get("/j", [](const Request &) {
        return Response::json(R"({"name":"alice"})");
    });
    auto r = router.get("/j");
    assert_no_throw([&]{ r.assert_json(); }, "assert_json passes");
    assert_no_throw([&]{ r.assert_json_contains("\"name\""); }, "assert_json_contains passes");
    assert_throws([&]{ r.assert_json_contains("\"missing\""); }, "assert_json_contains throws");
}

static void test_assert_redirect() {
    std::cout << "--- TestResponse assert_redirect ---\n";
    TestRouter router;
    router.get("/redir", [](const Request &) {
        return Response::redirect("/home");
    });
    auto r = router.get("/redir");
    assert_no_throw([&]{ r.assert_redirect(); }, "assert_redirect passes");
    assert_no_throw([&]{ r.assert_redirect("/home"); }, "assert_redirect with location passes");
    assert_throws([&]{ r.assert_redirect("/wrong"); }, "assert_redirect wrong location throws");
}

static void test_assert_successful_failed() {
    std::cout << "--- TestResponse assert_successful/failed ---\n";
    TestRouter router;
    router.get("/ok",  [](const Request &) { return Response::text("ok"); });
    router.get("/err", [](const Request &) { return Response{"", 500, "text/plain", {}}; });

    assert_no_throw([&]{ router.get("/ok").assert_successful(); }, "assert_successful on 200");
    assert_throws([&]{ router.get("/ok").assert_failed(); }, "assert_failed throws on 200");
    assert_no_throw([&]{ router.get("/err").assert_failed(); }, "assert_failed on 500");
}

static void test_assert_content_type() {
    std::cout << "--- TestResponse assert_content_type ---\n";
    TestRouter router;
    router.get("/j", [](const Request &) { return Response::json(R"({})"); });
    auto r = router.get("/j");
    assert_no_throw([&]{ r.assert_content_type("application/json"); }, "content_type check passes");
    assert_throws([&]{ r.assert_content_type("text/html"); }, "wrong content_type throws");
}

int main() {
    test_basic_get();
    test_404();
    test_route_params();
    test_nested_params();
    test_post_body();
    test_query_string();
    test_middleware();
    test_method_routing();
    test_assert_ok();
    test_assert_see_dont_see();
    test_assert_json();
    test_assert_redirect();
    test_assert_successful_failed();
    test_assert_content_type();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
