#pragma once
/// caramel/http/throttle.hpp — HTTP rate-limiting (throttle) middleware.
///
/// Usage (in app bootstrap or route group):
///   // 60 requests per minute, keyed by IP:
///   app.use(caramel::http::Throttle::per_minute(60));
///
///   // 10 requests per second per authenticated user (custom key):
///   app.use(caramel::http::Throttle::make(10, 1s, [](const Request &r) {
///       return r.header("X-User-Id", r.remote_addr);
///   }));
///
/// Exceeded requests receive HTTP 429 with headers:
///   X-RateLimit-Limit:     maximum requests in the window
///   X-RateLimit-Remaining: remaining requests (0 when exceeded)
///   Retry-After:           seconds until the window resets
#include <caramel/http.hpp>
#include <chrono>
#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

namespace caramel::http {

/// Sliding-window HTTP throttle middleware.
class Throttle {
  public:
    using Clock    = std::chrono::steady_clock;
    using Duration = Clock::duration;
    using KeyFn    = std::function<std::string(const Request &)>;

    /// Create a throttle for `max_hits` requests per `window`.
    /// `key_fn` extracts the rate-limit key from the request (default: remote IP).
    static Throttle make(int64_t max_hits, Duration window, KeyFn key_fn = nullptr) {
        Throttle t;
        t.max_hits_ = max_hits;
        t.window_   = window;
        t.key_fn_   = key_fn ? std::move(key_fn) : default_key;
        return t;
    }

    /// Convenience: `max_hits` per minute.
    static Throttle per_minute(int64_t max_hits) {
        return make(max_hits, std::chrono::minutes(1));
    }

    /// Convenience: `max_hits` per second.
    static Throttle per_second(int64_t max_hits) {
        return make(max_hits, std::chrono::seconds(1));
    }

    /// Convenience: `max_hits` per hour.
    static Throttle per_hour(int64_t max_hits) {
        return make(max_hits, std::chrono::hours(1));
    }

    /// Middleware handler: call as `app.use(throttle)` or in a route group.
    Response operator()(const Request &req, const Application::Next &next) const {
        const std::string key = key_fn_(req);
        int64_t remaining = 0;
        int64_t retry_after = 0;
        const bool allowed = attempt(key, remaining, retry_after);

        if (!allowed) {
            Response r = Response::json(
                R"({"message":"Too Many Requests","retry_after":)" +
                std::to_string(retry_after) + "}", 429);
            r.headers["X-RateLimit-Limit"]     = std::to_string(max_hits_);
            r.headers["X-RateLimit-Remaining"] = "0";
            r.headers["Retry-After"]           = std::to_string(retry_after);
            return r;
        }

        Response resp = next();
        resp.headers["X-RateLimit-Limit"]     = std::to_string(max_hits_);
        resp.headers["X-RateLimit-Remaining"] = std::to_string(remaining);
        return resp;
    }

  private:
    int64_t  max_hits_{60};
    Duration window_{std::chrono::minutes(1)};
    KeyFn    key_fn_{default_key};

    struct State {
        mutable std::mutex              mu;
        std::unordered_map<std::string, std::deque<Clock::time_point>> hits;
    };
    mutable std::shared_ptr<State> state_{std::make_shared<State>()};

    static std::string default_key(const Request &req) {
        // Prefer X-Forwarded-For (first element) over remote_addr.
        const auto fwd = req.header("x-forwarded-for");
        if (!fwd.empty()) {
            const auto comma = fwd.find(',');
            return comma == std::string::npos ? fwd : fwd.substr(0, comma);
        }
        return req.remote_addr;
    }

    // Returns true if allowed; sets remaining and retry_after (seconds).
    bool attempt(const std::string &key, int64_t &remaining, int64_t &retry_after) const {
        const auto now = Clock::now();
        std::lock_guard lock(state_->mu);
        auto &dq = state_->hits[key];
        // Prune hits outside the window.
        while (!dq.empty() && now - dq.front() >= window_)
            dq.pop_front();
        if (static_cast<int64_t>(dq.size()) >= max_hits_) {
            // Retry after the oldest hit expires.
            const auto expires = dq.front() + window_;
            const auto diff = std::chrono::duration_cast<std::chrono::seconds>(expires - now);
            retry_after = diff.count() > 0 ? diff.count() : 1;
            remaining = 0;
            return false;
        }
        dq.push_back(now);
        remaining = max_hits_ - static_cast<int64_t>(dq.size());
        return true;
    }
};

} // namespace caramel::http
