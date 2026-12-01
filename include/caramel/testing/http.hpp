#pragma once
// caramel/testing/http.hpp
// HTTP testing helpers — inspired by Laravel's Illuminate\Testing\TestResponse.
//
// Provides an in-process router and TestResponse for testing route handlers
// without starting a network server.
//
// Usage:
//   TestRouter router;
//   router.get("/users",     [](const Request &) { return Response::json("[...]"); });
//   router.get("/users/:id", [](const Request &req) {
//       return Response::json("{\"id\":\"" + req.param("id") + "\"}");
//   });
//
//   auto resp = router.call("GET", "/users");
//   resp.assert_ok();              // status == 200
//   resp.assert_status(200);
//   resp.assert_json_contains("id");
//   resp.assert_see("alice");
//   resp.assert_header("content-type", "application/json");
//
//   auto resp2 = router.call("GET", "/users/42");
//   resp2.assert_json_contains("\"id\":\"42\"");

#include <caramel/http.hpp>

#include <functional>
#include <optional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::testing {

// ---------------------------------------------------------------------------
// TestResponse — wraps Response with assertion helpers
// ---------------------------------------------------------------------------
class TestResponse {
public:
    explicit TestResponse(Response response)
        : response_(std::move(response)) {}

    // ---- accessors ----
    int         status()       const { return response_.status; }
    std::string body()         const { return response_.body; }
    std::string content_type() const { return response_.content_type; }

    std::optional<std::string> header(const std::string &name) const {
        auto it = response_.headers.find(name);
        if (it != response_.headers.end()) return it->second;
        return std::nullopt;
    }

    bool is_redirect() const {
        return response_.status >= 300 && response_.status < 400;
    }

    // ---- assertions ----

    // Assert HTTP status code
    TestResponse &assert_status(int expected) {
        if (response_.status != expected)
            fail("Expected status " + std::to_string(expected) +
                 " but got " + std::to_string(response_.status));
        return *this;
    }

    TestResponse &assert_ok()           { return assert_status(200); }
    TestResponse &assert_created()      { return assert_status(201); }
    TestResponse &assert_no_content()   { return assert_status(204); }
    TestResponse &assert_not_found()    { return assert_status(404); }
    TestResponse &assert_forbidden()    { return assert_status(403); }
    TestResponse &assert_unauthorized() { return assert_status(401); }

    TestResponse &assert_redirect(const std::string &location = "") {
        if (!is_redirect())
            fail("Expected a redirect but got status " + std::to_string(response_.status));
        if (!location.empty()) {
            auto loc = header("Location");
            if (!loc || *loc != location)
                fail("Expected redirect to " + location);
        }
        return *this;
    }

    // Assert response body contains the needle
    TestResponse &assert_see(const std::string &needle) {
        if (response_.body.find(needle) == std::string::npos)
            fail("Response does not contain: " + needle);
        return *this;
    }

    TestResponse &assert_dont_see(const std::string &needle) {
        if (response_.body.find(needle) != std::string::npos)
            fail("Response unexpectedly contains: " + needle);
        return *this;
    }

    // Assert the body is exactly the given string
    TestResponse &assert_exact(const std::string &expected) {
        if (response_.body != expected)
            fail("Body mismatch. Expected:\n" + expected + "\nGot:\n" + response_.body);
        return *this;
    }

    // Assert response body is empty
    TestResponse &assert_empty() { return assert_exact(""); }

    // Assert a header exists and optionally has a specific value
    TestResponse &assert_header(const std::string &name,
                                const std::string &value = "") {
        auto h = header(name);
        if (!h) {
            // Also check content_type for the content-type header
            if (name == "content-type" || name == "Content-Type") {
                if (!value.empty() && response_.content_type.find(value) == std::string::npos)
                    fail("Content-Type mismatch: expected '" + value +
                         "' in '" + response_.content_type + "'");
                return *this;
            }
            fail("Missing header: " + name);
        }
        if (!value.empty() && *h != value)
            fail("Header " + name + " expected '" + value + "' but got '" + *h + "'");
        return *this;
    }

    // Assert the response content-type contains a substring
    TestResponse &assert_content_type(const std::string &fragment) {
        if (response_.content_type.find(fragment) == std::string::npos)
            fail("Content-Type '" + response_.content_type +
                 "' does not contain '" + fragment + "'");
        return *this;
    }

    TestResponse &assert_json() {
        return assert_content_type("application/json");
    }

    // Assert the JSON body contains a string fragment (simple text search)
    TestResponse &assert_json_contains(const std::string &fragment) {
        assert_json();
        return assert_see(fragment);
    }

    // Assert status is in the 2xx range
    TestResponse &assert_successful() {
        if (response_.status < 200 || response_.status >= 300)
            fail("Expected 2xx status but got " + std::to_string(response_.status));
        return *this;
    }

    // Assert status is NOT in the 2xx range
    TestResponse &assert_failed() {
        if (response_.status >= 200 && response_.status < 300)
            fail("Expected non-2xx status but got " + std::to_string(response_.status));
        return *this;
    }

    // Raw response access
    const Response &response() const { return response_; }

private:
    [[noreturn]] static void fail(const std::string &msg) {
        throw std::logic_error("TestResponse assertion failed: " + msg);
    }

    Response response_;
};

// ---------------------------------------------------------------------------
// Internal route entry for TestRouter
// ---------------------------------------------------------------------------
struct TestRoute {
    std::string method;        // "GET", "POST", etc.
    std::string pattern;       // original pattern like "/users/:id"
    std::regex  regex_;        // compiled pattern
    std::vector<std::string> param_names;
    Application::Handler handler;
};

// ---------------------------------------------------------------------------
// TestRouter — in-process router for testing (no network)
// ---------------------------------------------------------------------------
class TestRouter {
public:
    // Register route handlers (same API as Application)
    TestRouter &get(std::string path, Application::Handler h) {
        add_route("GET", std::move(path), std::move(h)); return *this;
    }
    TestRouter &post(std::string path, Application::Handler h) {
        add_route("POST", std::move(path), std::move(h)); return *this;
    }
    TestRouter &put(std::string path, Application::Handler h) {
        add_route("PUT", std::move(path), std::move(h)); return *this;
    }
    TestRouter &patch(std::string path, Application::Handler h) {
        add_route("PATCH", std::move(path), std::move(h)); return *this;
    }
    TestRouter &delete_(std::string path, Application::Handler h) {
        add_route("DELETE", std::move(path), std::move(h)); return *this;
    }

    // Add global middleware
    TestRouter &use(Application::Middleware mw) {
        middleware_.push_back(std::move(mw)); return *this;
    }

    // Dispatch a request in-process, return TestResponse
    TestResponse call(const std::string &method,
                      const std::string &path,
                      const std::string &body = "",
                      std::map<std::string, std::string, std::less<>> headers = {}) const {
        Request req;
        req.method = method;
        req.path   = path;
        req.body   = body;
        req.headers = std::move(headers);

        // Parse query string from path
        auto qpos = req.path.find('?');
        if (qpos != std::string::npos) {
            req.query  = parse_query(req.path.substr(qpos + 1));
            req.path   = req.path.substr(0, qpos);
        }

        // Find matching route
        for (auto &route : routes_) {
            if (route.method != method) continue;
            std::smatch m;
            if (std::regex_match(req.path, m, route.regex_)) {
                // Extract named params
                for (std::size_t i = 0; i < route.param_names.size(); ++i)
                    req.params[route.param_names[i]] = m[i + 1].str();

                // Apply middleware chain
                auto call_handler = [&req, &route]() -> Response {
                    return route.handler(req);
                };

                // Build middleware chain
                std::function<Response()> next = call_handler;
                for (auto it = middleware_.rbegin(); it != middleware_.rend(); ++it) {
                    auto &mw = *it;
                    auto inner = next;
                    next = [&req, &mw, inner]() -> Response {
                        return mw(req, inner);
                    };
                }

                return TestResponse{next()};
            }
        }

        // No route matched — 404
        return TestResponse{Response{R"({"message":"Not Found"})", 404,
                                     "application/json", {}}};
    }

    // Convenience helpers that mirror Laravel test helpers
    TestResponse get(const std::string &path,
                     std::map<std::string, std::string, std::less<>> headers = {}) {
        return call("GET", path, "", std::move(headers));
    }
    TestResponse post(const std::string &path, const std::string &body = "",
                      std::map<std::string, std::string, std::less<>> headers = {}) {
        return call("POST", path, body, std::move(headers));
    }
    TestResponse put(const std::string &path, const std::string &body = "") {
        return call("PUT", path, body);
    }
    TestResponse delete_(const std::string &path) {
        return call("DELETE", path);
    }

private:
    void add_route(std::string method, std::string pattern,
                   Application::Handler handler) {
        TestRoute r;
        r.method  = std::move(method);
        r.pattern = pattern;

        // Convert /path/:param to regex
        std::string regex_str = "^";
        std::vector<std::string> params;
        bool in_param = false;
        std::string param_name;
        for (char c : pattern) {
            if (c == ':') {
                in_param = true;
                param_name.clear();
            } else if (in_param) {
                if (c == '/' || c == '.' || c == '-') {
                    params.push_back(param_name);
                    regex_str += "([^/]+)";
                    regex_str += (c == '/') ? "/" : std::string(1, c);
                    in_param = false;
                } else {
                    param_name += c;
                }
            } else {
                if (c == '/' || c == '.' || c == '-') {
                    regex_str += (c == '/') ? "/" : std::string(1, c);
                } else {
                    regex_str += std::regex_replace(
                        std::string(1, c), std::regex("[\\[\\]{}()+*?^$|\\\\]"), "\\$0");
                }
            }
        }
        if (in_param) {
            params.push_back(param_name);
            regex_str += "([^/]+)";
        }
        regex_str += "$";

        r.param_names = std::move(params);
        r.regex_      = std::regex(regex_str);
        r.handler     = std::move(handler);
        routes_.push_back(std::move(r));
    }

    static std::map<std::string, std::string, std::less<>> parse_query(
            const std::string &qs) {
        std::map<std::string, std::string, std::less<>> result;
        std::istringstream ss(qs);
        std::string pair;
        while (std::getline(ss, pair, '&')) {
            auto eq = pair.find('=');
            if (eq != std::string::npos)
                result[pair.substr(0, eq)] = pair.substr(eq + 1);
            else if (!pair.empty())
                result[pair] = "";
        }
        return result;
    }

    std::vector<TestRoute>              routes_;
    std::vector<Application::Middleware> middleware_;
};

} // namespace caramel::testing
