/// tests/security.cpp — unit tests for HTTP throttle and CSRF middleware
#include <caramel/http.hpp>
#include <caramel/http/csrf.hpp>
#include <caramel/http/throttle.hpp>
#include <cassert>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>

using namespace caramel;
using namespace caramel::http;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static Request make_request(std::string method = "GET",
                             std::string ip    = "1.2.3.4",
                             std::string body  = "") {
    Request r;
    r.method      = std::move(method);
    r.path        = "/test";
    r.body        = std::move(body);
    r.remote_addr = std::move(ip);
    return r;
}

static Application::Next make_next(int status = 200, std::string body = "ok") {
    return [status, body = std::move(body)]() -> Response {
        return Response::text(body, status);
    };
}

// ---------------------------------------------------------------------------
// Throttle tests
// ---------------------------------------------------------------------------

static void test_throttle_allows_within_limit() {
    std::cout << "\n[Throttle: allow within limit]\n";
    auto t = Throttle::per_second(5);
    for (int i = 0; i < 5; ++i) {
        auto r = t(make_request(), make_next());
        require(r.status == 200, "request within limit is 200");
        require(r.headers.count("X-RateLimit-Limit") > 0, "has X-RateLimit-Limit header");
        require(r.headers.at("X-RateLimit-Limit") == "5", "limit header == 5");
    }
}

static void test_throttle_blocks_excess() {
    std::cout << "\n[Throttle: block excess requests]\n";
    auto t = Throttle::per_second(3);
    for (int i = 0; i < 3; ++i)
        t(make_request(), make_next()); // consume all slots

    auto r = t(make_request(), make_next());
    require(r.status == 429, "4th request is 429");
    require(r.headers.count("Retry-After") > 0, "has Retry-After");
    require(r.headers.at("X-RateLimit-Remaining") == "0", "remaining == 0");
}

static void test_throttle_separate_keys() {
    std::cout << "\n[Throttle: separate keys per IP]\n";
    auto t = Throttle::per_second(2);
    // IP A uses 2 slots.
    t(make_request("GET", "10.0.0.1"), make_next());
    t(make_request("GET", "10.0.0.1"), make_next());
    // IP A is now blocked.
    auto r_a = t(make_request("GET", "10.0.0.1"), make_next());
    require(r_a.status == 429, "IP A blocked after 2 requests");
    // IP B is unaffected.
    auto r_b = t(make_request("GET", "10.0.0.2"), make_next());
    require(r_b.status == 200, "IP B still allowed");
}

static void test_throttle_per_minute_factory() {
    std::cout << "\n[Throttle: per_minute factory]\n";
    auto t = Throttle::per_minute(100);
    auto r = t(make_request(), make_next());
    require(r.status == 200, "per_minute factory allows first request");
    require(r.headers.at("X-RateLimit-Limit") == "100", "limit is 100");
}

static void test_throttle_custom_key() {
    std::cout << "\n[Throttle: custom key function]\n";
    auto t = Throttle::make(2, std::chrono::seconds(1), [](const Request &r) {
        return r.header("x-user-id", r.remote_addr);
    });
    Request req = make_request();
    req.headers["x-user-id"] = "user42";

    t(req, make_next());
    t(req, make_next());
    auto r = t(req, make_next());
    require(r.status == 429, "custom key: 3rd request blocked for user42");

    // Different user is unaffected.
    Request req2 = make_request();
    req2.headers["x-user-id"] = "user99";
    auto r2 = t(req2, make_next());
    require(r2.status == 200, "different custom key unaffected");
}

static void test_throttle_x_forwarded_for() {
    std::cout << "\n[Throttle: X-Forwarded-For header]\n";
    auto t = Throttle::per_second(1);
    Request req = make_request("GET", "10.10.10.10");
    req.headers["x-forwarded-for"] = "203.0.113.1, 10.10.10.10";

    t(req, make_next()); // first request uses 203.0.113.1
    auto r = t(req, make_next());
    require(r.status == 429, "X-Forwarded-For key used for rate limiting");
}

// ---------------------------------------------------------------------------
// CSRF tests
// ---------------------------------------------------------------------------

static void test_csrf_get_allowed_without_token() {
    std::cout << "\n[CSRF: GET passes without token]\n";
    auto csrf = Csrf::make("secret-key-32-bytes-long!!!!!");
    auto r = csrf(make_request("GET"), make_next());
    require(r.status == 200, "GET allowed without CSRF token");
    require(r.headers.count("Set-Cookie") > 0, "CSRF cookie set on GET");
}

static void test_csrf_post_without_token_rejected() {
    std::cout << "\n[CSRF: POST without token is 419]\n";
    auto csrf = Csrf::make("secret-key-32-bytes-long!!!!!");
    auto r = csrf(make_request("POST"), make_next());
    require(r.status == 419, "POST without CSRF token is 419");
}

static void test_csrf_post_with_valid_header_token() {
    std::cout << "\n[CSRF: POST with X-CSRF-Token header passes]\n";
    auto csrf = Csrf::make("secret-key-32-bytes-long!!!!!");
    // 1. GET to obtain the nonce cookie.
    Request get_req = make_request("GET");
    auto get_resp = csrf(get_req, make_next());
    // Extract nonce from Set-Cookie.
    const std::string &sc = get_resp.headers.at("Set-Cookie");
    const std::string prefix = "_caramel_token=";
    const auto pos = sc.find(prefix);
    assert(pos != std::string::npos);
    const auto nonce_start = pos + prefix.size();
    const auto nonce_end   = sc.find(';', nonce_start);
    const std::string nonce = sc.substr(nonce_start, nonce_end - nonce_start);

    // 2. Build POST with correct cookie and token.
    Request post_req = make_request("POST");
    post_req.headers["cookie"] = "_caramel_token=" + nonce;
    // token_for computes the expected HMAC token.
    const std::string token = csrf.token_for(post_req);
    post_req.headers["x-csrf-token"] = token;

    auto post_resp = csrf(post_req, make_next());
    require(post_resp.status == 200, "POST with valid X-CSRF-Token is 200");
}

static void test_csrf_post_with_body_token() {
    std::cout << "\n[CSRF: POST with _token body field passes]\n";
    auto csrf = Csrf::make("my-secret-key-for-testing!!");
    Request get_req = make_request("GET");
    auto get_resp = csrf(get_req, make_next());
    const std::string &sc = get_resp.headers.at("Set-Cookie");
    const std::string prefix = "_caramel_token=";
    const auto pos = sc.find(prefix);
    assert(pos != std::string::npos);
    const auto nonce_start = pos + prefix.size();
    const auto nonce_end   = sc.find(';', nonce_start);
    const std::string nonce = sc.substr(nonce_start, nonce_end - nonce_start);

    Request post_req = make_request("POST");
    post_req.headers["cookie"] = "_caramel_token=" + nonce;
    const std::string token = csrf.token_for(post_req);
    post_req.body = "name=Alice&_token=" + token;
    post_req.headers["content-type"] = "application/x-www-form-urlencoded";

    auto post_resp = csrf(post_req, make_next());
    require(post_resp.status == 200, "POST with _token body field is 200");
}

static void test_csrf_wrong_token_rejected() {
    std::cout << "\n[CSRF: wrong token is 419]\n";
    auto csrf = Csrf::make("secret-key-32-bytes-long!!!!!");
    Request get_req = make_request("GET");
    auto get_resp = csrf(get_req, make_next());
    const std::string &sc = get_resp.headers.at("Set-Cookie");
    const std::string prefix = "_caramel_token=";
    const auto pos = sc.find(prefix);
    const auto nonce_start = pos + prefix.size();
    const auto nonce_end   = sc.find(';', nonce_start);
    const std::string nonce = sc.substr(nonce_start, nonce_end - nonce_start);

    Request post_req = make_request("POST");
    post_req.headers["cookie"] = "_caramel_token=" + nonce;
    post_req.headers["x-csrf-token"] = "deadbeef"; // wrong token

    auto r = csrf(post_req, make_next());
    require(r.status == 419, "POST with wrong token is 419");
}

static void test_csrf_put_delete_patch_checked() {
    std::cout << "\n[CSRF: PUT/DELETE/PATCH all require token]\n";
    auto csrf = Csrf::make("secret-key-32-bytes-long!!!!!");
    for (const std::string method : {"PUT", "DELETE", "PATCH"}) {
        auto r = csrf(make_request(method), make_next());
        require(r.status == 419, (method + " without token is 419").c_str());
    }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== Throttle ===\n";
    test_throttle_allows_within_limit();
    test_throttle_blocks_excess();
    test_throttle_separate_keys();
    test_throttle_per_minute_factory();
    test_throttle_custom_key();
    test_throttle_x_forwarded_for();

    std::cout << "\n=== CSRF ===\n";
    test_csrf_get_allowed_without_token();
    test_csrf_post_without_token_rejected();
    test_csrf_post_with_valid_header_token();
    test_csrf_post_with_body_token();
    test_csrf_wrong_token_rejected();
    test_csrf_put_delete_patch_checked();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
