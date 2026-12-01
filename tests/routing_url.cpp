/// tests/routing_url.cpp — unit tests for named route URL generation
/// and Response::file() / Response::download()
#include <caramel/http.hpp>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Named route URL generation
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
// Response::file() and Response::download()
// ---------------------------------------------------------------------------

static void test_response_file_ok() {
    std::cout << "\n[Response::file — existing file]\n";
    const std::filesystem::path tmp =
        std::filesystem::temp_directory_path() / "caramel_test_resp.html";
    { std::ofstream f(tmp); f << "<h1>Hello</h1>"; }
    auto r = Response::file(tmp);
    require(r.status == 200, "file() returns 200 for existing file");
    require(r.body == "<h1>Hello</h1>", "file() body matches file contents");
    require(r.content_type == "text/html; charset=utf-8", "file() sets HTML MIME type");
    require(r.headers.count("Content-Disposition") == 0, "file() has no Content-Disposition");
    std::filesystem::remove(tmp);
}

static void test_response_file_missing() {
    std::cout << "\n[Response::file — missing file]\n";
    auto r = Response::file("/nonexistent/path/xyz.pdf");
    require(r.status == 404, "file() returns 404 for missing file");
}

static void test_response_download() {
    std::cout << "\n[Response::download — forced download]\n";
    const std::filesystem::path tmp =
        std::filesystem::temp_directory_path() / "caramel_test_dl.csv";
    { std::ofstream f(tmp); f << "id,name\n1,Alice"; }
    auto r = Response::download(tmp, "report.csv");
    require(r.status == 200, "download() returns 200");
    require(r.content_type == "text/csv", "download() sets CSV MIME type");
    require(r.headers.count("Content-Disposition") > 0, "download() sets Content-Disposition");
    require(r.headers.at("Content-Disposition").find("attachment") != std::string::npos,
            "Content-Disposition is attachment");
    require(r.headers.at("Content-Disposition").find("report.csv") != std::string::npos,
            "Content-Disposition includes download name");
    std::filesystem::remove(tmp);
}

static void test_response_download_default_name() {
    std::cout << "\n[Response::download — default filename]\n";
    const std::filesystem::path tmp =
        std::filesystem::temp_directory_path() / "caramel_default.txt";
    { std::ofstream f(tmp); f << "data"; }
    auto r = Response::download(tmp);
    require(r.headers.at("Content-Disposition").find("caramel_default.txt") != std::string::npos,
            "default download name uses filename");
    std::filesystem::remove(tmp);
}

static void test_mime_types() {
    std::cout << "\n[Response::file — MIME type detection]\n";
    struct { const char *path; const char *mime; } cases[] = {
        {"/f.json",  "application/json"},
        {"/f.pdf",   "application/pdf"},
        {"/f.png",   "image/png"},
        {"/f.svg",   "image/svg+xml"},
        {"/f.wasm",  "application/wasm"},
        {"/f.bin",   "application/octet-stream"},
    };
    for (const auto &[path, mime] : cases) {
        const std::filesystem::path p =
            std::filesystem::temp_directory_path() /
            std::filesystem::path(path).filename();
        { std::ofstream f(p); f << "x"; }
        auto r = Response::file(p);
        require(r.content_type == mime, (std::string("MIME for ") + path).c_str());
        std::filesystem::remove(p);
    }
}

// ---------------------------------------------------------------------------
// Response fluent builder methods
// ---------------------------------------------------------------------------

static void test_response_with_header() {
    std::cout << "\n[Response fluent — with_header]\n";
    auto r = Response::text("ok").with_header("X-Custom", "value");
    require(r.headers.count("X-Custom") > 0, "with_header sets header");
    require(r.headers.at("X-Custom") == "value", "with_header stores value");
    // Chaining
    auto r2 = Response::text("ok")
                  .with_header("X-A", "1")
                  .with_header("X-B", "2");
    require(r2.headers.at("X-A") == "1", "chained with_header X-A");
    require(r2.headers.at("X-B") == "2", "chained with_header X-B");
}

static void test_response_with_status() {
    std::cout << "\n[Response fluent — with_status]\n";
    auto r = Response::text("created").with_status(201);
    require(r.status == 201, "with_status sets status");
}

static void test_response_with_content_type() {
    std::cout << "\n[Response fluent — with_content_type]\n";
    auto r = Response::text("{}").with_content_type("application/json");
    require(r.content_type == "application/json", "with_content_type sets content_type");
}

static void test_response_with_cookie_string() {
    std::cout << "\n[Response fluent — with_cookie (raw string)]\n";
    auto r = Response::text("ok").with_cookie("session=abc; Path=/; HttpOnly");
    bool found = false;
    for (const auto &[k, v] : r.headers)
        if (v == "session=abc; Path=/; HttpOnly") found = true;
    require(found, "with_cookie stores raw cookie string");
}

static void test_response_with_cookie_named() {
    std::cout << "\n[Response fluent — with_cookie (named)]\n";
    auto r = Response::text("ok").with_cookie("token", "xyz", {{"Path", "/"}, {"HttpOnly", ""}});
    bool found = false;
    for (const auto &[k, v] : r.headers)
        if (v.find("token=xyz") != std::string::npos &&
            v.find("Path=/") != std::string::npos) found = true;
    require(found, "named with_cookie includes name=value and Path");
}

static void test_response_multiple_cookies() {
    std::cout << "\n[Response fluent — multiple cookies]\n";
    auto r = Response::text("ok")
                 .with_cookie("a=1")
                 .with_cookie("b=2");
    int cookie_count = 0;
    for (const auto &[k, v] : r.headers)
        if (k.starts_with("Set-Cookie")) ++cookie_count;
    require(cookie_count == 2, "multiple with_cookie calls stored separately");
}

// ---------------------------------------------------------------------------
// HttpException / abort helpers
// ---------------------------------------------------------------------------

static void test_abort_throws_http_exception() {
    std::cout << "\n[abort() — throws HttpException]\n";
    bool threw = false;
    int code = 0;
    try {
        caramel::abort(404, "Not Found");
    } catch (const caramel::HttpException &e) {
        threw = true;
        code = e.status();
    }
    require(threw, "abort() throws HttpException");
    require(code == 404, "abort() sets status 404");
}

static void test_abort_if() {
    std::cout << "\n[abort_if() — throws when condition true]\n";
    bool threw = false;
    try { caramel::abort_if(true, 403); } catch (const caramel::HttpException &e) {
        threw = true;
        require(e.status() == 403, "abort_if status 403");
    }
    require(threw, "abort_if(true) throws");
    // abort_if(false) must NOT throw
    bool no_throw = true;
    try { caramel::abort_if(false, 403); } catch (...) { no_throw = false; }
    require(no_throw, "abort_if(false) doesn't throw");
}

static void test_abort_unless() {
    std::cout << "\n[abort_unless() — throws when condition false]\n";
    bool threw = false;
    try { caramel::abort_unless(false, 401); } catch (const caramel::HttpException &e) {
        threw = true;
        require(e.status() == 401, "abort_unless status 401");
    }
    require(threw, "abort_unless(false) throws");
    bool no_throw = true;
    try { caramel::abort_unless(true, 401); } catch (...) { no_throw = false; }
    require(no_throw, "abort_unless(true) doesn't throw");
}

static void test_http_exception_default_message() {
    std::cout << "\n[HttpException — default messages]\n";
    caramel::HttpException e404(404);
    caramel::HttpException e500(500);
    require(std::string(e404.what()) == "Not Found", "404 default message");
    require(std::string(e500.what()) == "Internal Server Error", "500 default message");
}

static void test_response_no_content() {
    std::cout << "\n[Response::no_content / created / accepted]\n";
    auto nc = Response::no_content();
    require(nc.status == 204, "no_content() returns 204");
    auto cr = Response::created("/users/1", "created");
    require(cr.status == 201, "created() returns 201");
    require(cr.headers.at("Location") == "/users/1", "created() sets Location");
    auto ac = Response::accepted();
    require(ac.status == 202, "accepted() returns 202");
}

// ---------------------------------------------------------------------------
// Named middleware groups
// ---------------------------------------------------------------------------

static void test_middleware_group_applied() {
    std::cout << "\n[Middleware group — applied to group routes]\n";
    Application app;
    std::vector<std::string> calls;
    app.middleware_group("web", {
        [&calls](const Request &, const Application::Next &next) {
            calls.push_back("web");
            return next();
        }
    });
    app.group("web", "/api", [](RouteGroup &g) {
        g.get("/ping", [](const Request &) { return Response::text("pong"); });
    });
    // Verify route is registered
    bool found = false;
    for (const auto &r : app.routes())
        if (r.path == "/api/ping") found = true;
    require(found, "group('web', '/api') registers /api/ping");
}

static void test_middleware_group_unknown_name() {
    std::cout << "\n[Middleware group — unknown group name uses no extra middleware]\n";
    Application app;
    // Using an unregistered group name should not throw; it just adds no extra mw
    bool threw = false;
    try {
        app.group("nonexistent", "/test", [](RouteGroup &g) {
            g.get("/", [](const Request &) { return Response::text("ok"); });
        });
    } catch (...) { threw = true; }
    require(!threw, "group() with unknown middleware group name doesn't throw");
    bool found = false;
    for (const auto &r : app.routes())
        if (r.path == "/test/") found = true;
    require(found, "route registered despite unknown group name");
}

// ---------------------------------------------------------------------------
// Signed URL tests
// ---------------------------------------------------------------------------
static void test_signed_route_basic() {
    Application app;
    app.set_key("test-secret-key");
    app.set_base_url("http://localhost");
    app.route_name("profile", "GET", "/profile",
                   [](const Request &) { return Response::text("ok"); });

    std::string signed_url = app.signed_route("profile");
    require(signed_url.find("signature=") != std::string::npos,
            "signed_route: URL contains signature param");
    require(app.has_valid_signature(signed_url),
            "signed_route: signature is valid");

    // Tamper with the URL
    std::string tampered = signed_url;
    tampered.back() = (tampered.back() == 'a') ? 'b' : 'a';
    require(!app.has_valid_signature(tampered),
            "signed_route: tampered URL fails verification");
}

static void test_signed_route_with_params() {
    Application app;
    app.set_key("secret");
    app.set_base_url("http://example.com");
    app.route_name("users.show", "GET", "/users/:id",
                   [](const Request &) { return Response::text("ok"); });

    auto su = app.signed_route("users.show", {{"id", "42"}});
    require(su.find("/users/42") != std::string::npos, "signed_route: params substituted");
    require(app.has_valid_signature(su), "signed_route with params: valid");
}

static void test_temporary_signed_route() {
    Application app;
    app.set_key("my-key");
    app.set_base_url("http://app.local");
    app.route_name("download", "GET", "/download",
                   [](const Request &) { return Response::text("ok"); });

    // Valid for 1 hour
    auto tsu = app.temporary_signed_route("download", std::chrono::seconds{3600});
    require(tsu.find("expires=") != std::string::npos, "temporary_signed_route: has expires");
    require(tsu.find("signature=") != std::string::npos, "temporary_signed_route: has signature");
    require(app.has_valid_signature(tsu), "temporary_signed_route: valid when not expired");
}

static void test_expired_signed_route_fails() {
    Application app;
    app.set_key("my-key");
    app.set_base_url("http://app.local");
    app.route_name("resource", "GET", "/resource",
                   [](const Request &) { return Response::text("ok"); });

    // Create a URL that expired 1 second ago
    auto expired_url = app.temporary_signed_route("resource", std::chrono::seconds{-1});
    require(!app.has_valid_signature(expired_url),
            "temporary_signed_route: expired URL fails verification");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== Named route URL generation ===\n";
    test_named_route_url_no_params();
    test_named_route_url_with_params();
    test_named_route_multiple_params();
    test_named_route_routes_list();
    test_unknown_route_throws();
    test_named_route_scoped_handler();

    std::cout << "\n=== Response::file / download ===\n";
    test_response_file_ok();
    test_response_file_missing();
    test_response_download();
    test_response_download_default_name();
    test_mime_types();

    std::cout << "\n=== Response fluent builder ===\n";
    test_response_with_header();
    test_response_with_status();
    test_response_with_content_type();
    test_response_with_cookie_string();
    test_response_with_cookie_named();
    test_response_multiple_cookies();

    std::cout << "\n=== HttpException / abort helpers ===\n";
    test_abort_throws_http_exception();
    test_abort_if();
    test_abort_unless();
    test_http_exception_default_message();
    test_response_no_content();

    std::cout << "\n=== Named middleware groups ===\n";
    test_middleware_group_applied();
    test_middleware_group_unknown_name();

    std::cout << "\n=== Signed URLs ===\n";
    test_signed_route_basic();
    test_signed_route_with_params();
    test_temporary_signed_route();
    test_expired_signed_route_fails();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
