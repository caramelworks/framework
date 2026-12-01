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

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
