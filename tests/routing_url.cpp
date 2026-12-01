/// tests/routing_url.cpp — unit tests for named route URL generation
#include <caramel/http.hpp>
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
// Tests
// ---------------------------------------------------------------------------

static void test_named_route_url_no_params() {
    std::cout << "\n[Named route URL — no params]\n";
    Application app;
    app.route_name("home", "GET", "/", [](const Request &) { return Response::text("ok"); });
    require(app.url("home") == "/", "url(home) == /");
}

static void test_named_route_url_with_params() {
    std::cout << "\n[Named route URL — with :param]\n";
    Application app;
    app.route_name("users.show", "GET", "/users/:id",
                   [](const Request &) { return Response::text("ok"); });
    require(app.url("users.show", {{"id", "42"}}) == "/users/42",
            "url(users.show, id=42) == /users/42");
    require(app.url("users.show", {{"id", "99"}}) == "/users/99",
            "url(users.show, id=99) == /users/99");
}

static void test_named_route_multiple_params() {
    std::cout << "\n[Named route URL — multiple params]\n";
    Application app;
    app.route_name("posts.comments.show", "GET", "/posts/:post_id/comments/:comment_id",
                   [](const Request &) { return Response::text("ok"); });
    const auto u = app.url("posts.comments.show", {{"post_id", "5"}, {"comment_id", "12"}});
    require(u == "/posts/5/comments/12", "multi-param URL substitution");
}

static void test_named_route_routes_list() {
    std::cout << "\n[Named route — appears in routes() list]\n";
    Application app;
    app.route_name("api.users", "GET", "/api/users",
                   [](const Request &) { return Response::text("ok"); });
    app.get("/anon", [](const Request &) { return Response::text("ok"); });
    bool found_named = false, found_anon = false;
    for (const auto &r : app.routes()) {
        if (r.name == "api.users" && r.path == "/api/users") found_named = true;
        if (r.name.empty() && r.path == "/anon") found_anon = true;
    }
    require(found_named, "named route in routes() list with correct name");
    require(found_anon, "anonymous route has empty name in routes() list");
}

static void test_unknown_route_throws() {
    std::cout << "\n[Named route — unknown name throws]\n";
    Application app;
    bool threw = false;
    try {
        app.url("does.not.exist");
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    require(threw, "url() throws for unknown route name");
}

static void test_named_route_scoped_handler() {
    std::cout << "\n[Named route — ScopedHandler overload]\n";
    Application app;
    app.route_name("scoped.test", "POST", "/scoped",
                   Application::ScopedHandler([](const Request &, Container &) {
                       return Response::text("ok");
                   }));
    require(app.url("scoped.test") == "/scoped", "ScopedHandler overload sets name");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    test_named_route_url_no_params();
    test_named_route_url_with_params();
    test_named_route_multiple_params();
    test_named_route_routes_list();
    test_unknown_route_throws();
    test_named_route_scoped_handler();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
