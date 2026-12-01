// tests/http_client.cpp — unit tests for the outgoing HTTP client
#include <caramel/http_client.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}
// RAII guard to reset fake state after each test block.
struct FakeGuard {
    ~FakeGuard() { caramel::Http::reset_fake(); }
};
} // namespace

int main() {
    try {
        // --- HttpResponse: status and body ---
        {
            caramel::HttpResponse r{200, "hello"};
            require(r.status() == 200, "status 200");
            require(r.body() == "hello", "body");
            require(r.ok(), "ok");
            require(r.successful(), "successful");
            require(!r.failed(), "not failed");
            require(!r.client_error(), "not client error");
            require(!r.server_error(), "not server error");
        }
        {
            caramel::HttpResponse r{404, "not found"};
            require(!r.ok(), "404 not ok");
            require(r.client_error(), "404 client error");
        }
        {
            caramel::HttpResponse r{503, "unavailable"};
            require(r.server_error(), "503 server error");
        }
        {
            caramel::HttpResponse r{201, "created"};
            require(r.ok(), "201 ok");
        }

        // --- HttpResponse: headers ---
        {
            caramel::HttpResponse r{200, "body",
                {{"Content-Type", "application/json"}, {"X-Custom", "value"}}};
            require(r.header("Content-Type") == "application/json", "header exact");
            require(r.header("content-type") == "application/json", "header case-insensitive");
            require(r.header("X-Missing", "default") == "default", "header default");
            require(r.has_header("X-Custom"), "has_header");
            require(!r.has_header("X-Missing"), "not has_header");
        }

        // --- HttpResponse: throw_if_failed ---
        {
            caramel::HttpResponse ok_r{200, "ok"};
            ok_r.throw_if_failed(); // must not throw
            caramel::HttpResponse bad_r{500, "err"};
            bool threw = false;
            try { bad_r.throw_if_failed(); } catch (const caramel::HttpClientError &) { threw = true; }
            require(threw, "throw_if_failed throws on 500");
        }

        // --- Http::fake() default (200 OK) ---
        {
            FakeGuard _;
            caramel::Http::fake();
            auto r = caramel::Http::get("http://example.com/api");
            require(r.ok(), "fake default 200");
            caramel::Http::assert_request_count(1);
            caramel::Http::assert_sent_to("http://example.com/api");
        }

        // --- Http::fake() with handler ---
        {
            FakeGuard _;
            caramel::Http::fake([](const caramel::HttpRequestRecord &req) {
                return caramel::HttpResponse{200, "echo:" + req.url};
            });
            auto r = caramel::Http::get("http://example.com/users");
            require(r.body() == "echo:http://example.com/users", "handler receives url");
        }

        // --- Http::fake() records method ---
        {
            FakeGuard _;
            caramel::Http::fake();
            caramel::Http::post("http://example.com/data", "{\"x\":1}");
            auto recs = caramel::Http::recorded_requests();
            require(recs.size() == 1, "one recorded request");
            require(recs[0].method == "POST", "recorded method");
            require(recs[0].body == "{\"x\":1}", "recorded body");
        }

        // --- Http::fake_sequence ---
        {
            FakeGuard _;
            caramel::Http::fake_sequence({
                caramel::HttpResponse{503, "unavailable"},
                caramel::HttpResponse{200, "ok"},
            });
            auto r1 = caramel::Http::get("http://example.com/");
            require(r1.status() == 503, "sequence first");
            auto r2 = caramel::Http::get("http://example.com/");
            require(r2.status() == 200, "sequence second");
            caramel::Http::assert_request_count(2);
        }

        // --- Http::fake_sequence exhausted throws ---
        {
            FakeGuard _;
            caramel::Http::fake_sequence({caramel::HttpResponse{200, "only one"}});
            caramel::Http::get("http://example.com/");
            bool threw = false;
            try { caramel::Http::get("http://example.com/"); }
            catch (const caramel::HttpClientError &) { threw = true; }
            require(threw, "exhausted sequence throws");
        }

        // --- Http::assert_not_sent ---
        {
            FakeGuard _;
            caramel::Http::fake();
            caramel::Http::assert_not_sent();
            caramel::Http::get("http://example.com/");
            bool threw = false;
            try { caramel::Http::assert_not_sent(); }
            catch (const caramel::HttpClientError &) { threw = true; }
            require(threw, "assert_not_sent throws after request");
        }

        // --- Http::assert_sent_to throws if not sent ---
        {
            FakeGuard _;
            caramel::Http::fake();
            caramel::Http::get("http://example.com/a");
            bool threw = false;
            try { caramel::Http::assert_sent_to("http://example.com/b"); }
            catch (const caramel::HttpClientError &) { threw = true; }
            require(threw, "assert_sent_to throws for wrong url");
        }

        // --- Fluent: bearer_token adds Authorization header ---
        {
            FakeGuard _;
            caramel::Http::fake([](const caramel::HttpRequestRecord &req) {
                bool has = req.headers.count("Authorization") &&
                           req.headers.at("Authorization").starts_with("Bearer ");
                return caramel::HttpResponse{has ? 200 : 401, ""};
            });
            auto r = caramel::Http::bearer_token("secret").get("http://example.com/");
            require(r.ok(), "bearer token header sent");
        }

        // --- Fluent: basic_auth encodes correctly ---
        {
            FakeGuard _;
            caramel::Http::fake([](const caramel::HttpRequestRecord &req) {
                bool has = req.headers.count("Authorization") &&
                           req.headers.at("Authorization").starts_with("Basic ");
                return caramel::HttpResponse{has ? 200 : 401, ""};
            });
            auto r = caramel::Http::basic_auth("user", "pass").get("http://example.com/");
            require(r.ok(), "basic auth header sent");
        }

        // --- Fluent: with_headers passes custom headers ---
        {
            FakeGuard _;
            caramel::Http::fake([](const caramel::HttpRequestRecord &req) {
                bool has = req.headers.count("X-Request-ID") &&
                           req.headers.at("X-Request-ID") == "test-123";
                return caramel::HttpResponse{has ? 200 : 400, ""};
            });
            auto r = caramel::Http::with_header("X-Request-ID", "test-123")
                                   .get("http://example.com/");
            require(r.ok(), "custom header forwarded");
        }

        // --- Http::response() convenience builder ---
        {
            auto r = caramel::Http::response(201, "created", {{"Location", "/items/1"}});
            require(r.status() == 201, "response() status");
            require(r.body() == "created", "response() body");
            require(r.header("Location") == "/items/1", "response() header");
        }

        // --- Concurrent: get_async returns future ---
        {
            FakeGuard _;
            caramel::Http::fake([](const caramel::HttpRequestRecord &req) {
                return caramel::HttpResponse{200, "async:" + req.url};
            });
            auto f1 = caramel::Http::timeout(5).get_async("http://example.com/a");
            auto f2 = caramel::Http::timeout(5).get_async("http://example.com/b");
            auto r1 = f1.get();
            auto r2 = f2.get();
            require(r1.ok(), "async1 ok");
            require(r2.ok(), "async2 ok");
            require(r1.body().starts_with("async:"), "async1 body");
            require(r2.body().starts_with("async:"), "async2 body");
        }

        // --- reset_fake restores normal mode ---
        {
            caramel::Http::fake();
            caramel::Http::get("http://example.com/");
            caramel::Http::assert_request_count(1);
            caramel::Http::reset_fake();
            // After reset, assert_request_count(0) should pass (empty).
            caramel::Http::fake();
            caramel::Http::assert_not_sent();
            caramel::Http::reset_fake();
        }

        std::cout << "http_client: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
