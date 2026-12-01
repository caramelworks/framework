#pragma once
// caramel/http_client.hpp — Outgoing HTTP client with fluent builder, retry and fakes.
//
// Usage:
//   auto res = caramel::Http::get("http://example.com/api/users");
//   auto res = caramel::Http::timeout(5).with_headers({{"X-Token","abc"}}).post(url, body);
//
// Testing:
//   caramel::Http::fake([](auto &req) { return caramel::HttpResponse{200, "ok"}; });
//   caramel::Http::fake_sequence({caramel::HttpResponse{503}, caramel::HttpResponse{200, "ok"}});
//   caramel::Http::assert_request_count(2);
//   caramel::Http::reset_fake();
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// Forward-declare httplib client only when not in a pure-test context.
// We use a pimpl to avoid pulling httplib.h into user headers.
namespace caramel {

class HttpClientError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// ----- HttpResponse: response from an outgoing request ----------------------

class HttpResponse {
  public:
    HttpResponse() = default;
    HttpResponse(int status, std::string body,
                 std::map<std::string, std::string, std::less<>> headers = {})
        : status_(status), body_(std::move(body)), headers_(std::move(headers)) {}

    int status() const { return status_; }
    const std::string &body() const { return body_; }

    bool ok() const { return status_ >= 200 && status_ < 300; }
    bool successful() const { return ok(); }
    bool failed() const { return !ok(); }
    bool client_error() const { return status_ >= 400 && status_ < 500; }
    bool server_error() const { return status_ >= 500 && status_ < 600; }

    std::string header(std::string_view name, std::string default_val = "") const {
        // Case-insensitive search.
        for (const auto &[k, v] : headers_)
            if (ci_eq(k, name))
                return v;
        return default_val;
    }
    bool has_header(std::string_view name) const {
        for (const auto &[k, v] : headers_)
            if (ci_eq(k, name))
                return true;
        return false;
    }

    // Throw if the response is not successful.
    const HttpResponse &throw_if_failed() const {
        if (failed())
            throw HttpClientError("HTTP request failed with status " + std::to_string(status_));
        return *this;
    }

  private:
    int status_{0};
    std::string body_;
    std::map<std::string, std::string, std::less<>> headers_;

    static bool ci_eq(std::string_view a, std::string_view b) {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(a[i])) !=
                std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        }
        return true;
    }
};

// ----- Internal request descriptor (for fake matching / recording) -----------

struct HttpRequestRecord {
    std::string method;
    std::string url;
    std::string body;
    std::map<std::string, std::string, std::less<>> headers;
    std::string content_type;
};

// ----- Http global fake state ------------------------------------------------
namespace detail {
struct HttpFakeState {
    std::mutex mutex;
    bool enabled{false};
    std::function<HttpResponse(const HttpRequestRecord &)> handler;
    std::vector<HttpResponse> sequence; // used by fake_sequence
    std::size_t sequence_index{0};
    std::vector<HttpRequestRecord> requests; // recorded for assertions
};
inline HttpFakeState &global_fake() {
    static HttpFakeState state;
    return state;
}
// Record a request and return the fake response (throws if sequence exhausted).
inline std::optional<HttpResponse> check_fake(const HttpRequestRecord &rec) {
    auto &state = global_fake();
    std::lock_guard lock(state.mutex);
    if (!state.enabled)
        return std::nullopt;
    state.requests.push_back(rec);
    if (!state.sequence.empty()) {
        if (state.sequence_index >= state.sequence.size())
            throw HttpClientError("Http::fake_sequence exhausted; no more fake responses");
        return state.sequence[state.sequence_index++];
    }
    if (state.handler)
        return state.handler(rec);
    return HttpResponse{200, ""}; // default fake: 200 OK empty body
}
} // namespace detail

// ----- PendingRequest: fluent builder ----------------------------------------

class PendingRequest {
  public:
    PendingRequest() = default;

    PendingRequest &with_headers(std::map<std::string, std::string, std::less<>> headers) {
        for (auto &[k, v] : headers)
            headers_[k] = std::move(v);
        return *this;
    }
    PendingRequest &with_header(std::string key, std::string value) {
        headers_[std::move(key)] = std::move(value);
        return *this;
    }
    PendingRequest &accept(std::string content_type) {
        headers_["Accept"] = std::move(content_type);
        return *this;
    }
    PendingRequest &content_type(std::string ct) {
        content_type_ = std::move(ct);
        return *this;
    }
    PendingRequest &bearer_token(std::string token) {
        headers_["Authorization"] = "Bearer " + std::move(token);
        return *this;
    }
    PendingRequest &basic_auth(std::string username, std::string password) {
        // RFC 7617: base64(user:pass) — simple ASCII-safe implementation.
        const std::string creds = username + ":" + password;
        static constexpr char b64[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string encoded;
        int val = 0, bits = -6;
        for (unsigned char c : creds) {
            val = (val << 8) + c;
            bits += 8;
            while (bits >= 0) {
                encoded.push_back(b64[(val >> bits) & 0x3F]);
                bits -= 6;
            }
        }
        if (bits > -6) encoded.push_back(b64[((val << 8) >> (bits + 8)) & 0x3F]);
        while (encoded.size() % 4) encoded.push_back('=');
        headers_["Authorization"] = "Basic " + encoded;
        return *this;
    }
    PendingRequest &timeout(int seconds) {
        timeout_secs_ = seconds;
        return *this;
    }
    PendingRequest &retry(int times, int delay_seconds = 1) {
        retry_times_ = times;
        retry_delay_ = delay_seconds;
        return *this;
    }

    // ---- HTTP verbs ---------------------------------------------------------
    HttpResponse get(const std::string &url) { return send("GET", url, {}); }
    HttpResponse head(const std::string &url) { return send("HEAD", url, {}); }
    HttpResponse post(const std::string &url, std::string body = {}) {
        return send("POST", url, std::move(body));
    }
    HttpResponse put(const std::string &url, std::string body = {}) {
        return send("PUT", url, std::move(body));
    }
    HttpResponse patch(const std::string &url, std::string body = {}) {
        return send("PATCH", url, std::move(body));
    }
    HttpResponse delete_(const std::string &url) { return send("DELETE", url, {}); }

    // ---- Concurrent futures -------------------------------------------------
    std::future<HttpResponse> get_async(const std::string &url) {
        return std::async(std::launch::async, [*this, url]() mutable { return get(url); });
    }
    std::future<HttpResponse> post_async(const std::string &url, std::string body = {}) {
        return std::async(std::launch::async,
                          [*this, url, b = std::move(body)]() mutable { return post(url, b); });
    }

  private:
    std::map<std::string, std::string, std::less<>> headers_;
    std::string content_type_ = "application/json";
    int timeout_secs_ = 30;
    int retry_times_ = 0;
    int retry_delay_ = 1; // seconds

    HttpResponse send(const std::string &method, const std::string &url, std::string body);
};

// ----- Http static facade ----------------------------------------------------

class Http {
  public:
    // ---- Fluent builder shortcuts -------------------------------------------
    static PendingRequest with_headers(std::map<std::string, std::string, std::less<>> h) {
        return PendingRequest{}.with_headers(std::move(h));
    }
    static PendingRequest with_header(std::string key, std::string value) {
        return PendingRequest{}.with_header(std::move(key), std::move(value));
    }
    static PendingRequest accept(std::string ct) {
        return PendingRequest{}.accept(std::move(ct));
    }
    static PendingRequest bearer_token(std::string token) {
        return PendingRequest{}.bearer_token(std::move(token));
    }
    static PendingRequest basic_auth(std::string u, std::string p) {
        return PendingRequest{}.basic_auth(std::move(u), std::move(p));
    }
    static PendingRequest timeout(int seconds) {
        return PendingRequest{}.timeout(seconds);
    }
    static PendingRequest retry(int times, int delay = 1) {
        return PendingRequest{}.retry(times, delay);
    }

    // ---- Direct verb shortcuts ----------------------------------------------
    static HttpResponse get(const std::string &url) { return PendingRequest{}.get(url); }
    static HttpResponse head(const std::string &url) { return PendingRequest{}.head(url); }
    static HttpResponse post(const std::string &url, std::string body = {}) {
        return PendingRequest{}.post(url, std::move(body));
    }
    static HttpResponse put(const std::string &url, std::string body = {}) {
        return PendingRequest{}.put(url, std::move(body));
    }
    static HttpResponse patch(const std::string &url, std::string body = {}) {
        return PendingRequest{}.patch(url, std::move(body));
    }
    static HttpResponse delete_(const std::string &url) { return PendingRequest{}.delete_(url); }

    // ---- Pre-built response helper -----------------------------------------
    static HttpResponse response(int status, std::string body = {},
                                 std::map<std::string, std::string, std::less<>> headers = {}) {
        return HttpResponse{status, std::move(body), std::move(headers)};
    }

    // ---- Fake / testing API ------------------------------------------------
    // Intercept all requests with a callback.
    static void fake(std::function<HttpResponse(const HttpRequestRecord &)> handler) {
        auto &state = detail::global_fake();
        std::lock_guard lock(state.mutex);
        state.enabled = true;
        state.handler = std::move(handler);
        state.sequence.clear();
        state.sequence_index = 0;
        state.requests.clear();
    }
    // Intercept all requests and return 200 OK empty body.
    static void fake() {
        fake([](const HttpRequestRecord &) { return HttpResponse{200, ""}; });
    }
    // Return responses from a sequence (first request gets sequence[0], etc.)
    static void fake_sequence(std::vector<HttpResponse> responses) {
        auto &state = detail::global_fake();
        std::lock_guard lock(state.mutex);
        state.enabled = true;
        state.handler = nullptr;
        state.sequence = std::move(responses);
        state.sequence_index = 0;
        state.requests.clear();
    }
    // Clear fake state; real HTTP requests will be made again.
    static void reset_fake() {
        auto &state = detail::global_fake();
        std::lock_guard lock(state.mutex);
        state.enabled = false;
        state.handler = nullptr;
        state.sequence.clear();
        state.sequence_index = 0;
        state.requests.clear();
    }
    // Returns a copy of all recorded requests (while fake is active).
    static std::vector<HttpRequestRecord> recorded_requests() {
        auto &state = detail::global_fake();
        std::lock_guard lock(state.mutex);
        return state.requests;
    }
    // Assert the number of requests sent since fake() was called.
    static void assert_request_count(std::size_t expected) {
        const auto got = recorded_requests().size();
        if (got != expected)
            throw HttpClientError("Expected " + std::to_string(expected) +
                                  " HTTP requests but " + std::to_string(got) + " were sent");
    }
    static void assert_sent_to(const std::string &url) {
        for (const auto &r : recorded_requests())
            if (r.url == url)
                return;
        throw HttpClientError("No HTTP request was sent to: " + url);
    }
    static void assert_not_sent() { assert_request_count(0); }
};

} // namespace caramel

// PendingRequest::send is defined in src/http_client.cpp (requires httplib.h).
