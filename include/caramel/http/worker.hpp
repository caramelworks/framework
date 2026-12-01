#pragma once
// caramel/http/worker.hpp — HTTP worker lifecycle management
//
// Provides:
//   RequestScope       — per-request scoped key-value store (unique ID)
//   ConcurrencyLimiter — counting semaphore for bounded request concurrency
//   RequestTracker     — thread-safe in-flight counter with drain() support
//   ScopedRequest      — RAII guard: holds one limiter slot + one tracker entry
//   WorkerLifecycle    — composes limiter + tracker; acquire() → ScopedRequest
//
// Usage:
//   WorkerLifecycle lifecycle(/*max_concurrent=*/128);
//
//   // In each request handler:
//   auto req = lifecycle.acquire("req-id");   // blocks until slot available
//   if (!req) { /* 503 */ }
//   req->scope().set("user_id", "42");
//   // ... handle ...
//   // ScopedRequest destructs → slot released + in-flight decremented
//
//   // On graceful shutdown:
//   lifecycle.shutdown();  // close + drain

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace caramel::http {

// ---------------------------------------------------------------------------
// RequestScope — per-request scoped state container
// ---------------------------------------------------------------------------
class RequestScope {
public:
    explicit RequestScope(std::string id) : id_(std::move(id)) {}

    const std::string &id() const { return id_; }

    void set(const std::string &key, std::string value) {
        std::lock_guard lock(mu_);
        data_[key] = std::move(value);
    }

    std::optional<std::string> get(const std::string &key) const {
        std::lock_guard lock(mu_);
        auto it = data_.find(key);
        if (it == data_.end()) return std::nullopt;
        return it->second;
    }

    bool has(const std::string &key) const {
        std::lock_guard lock(mu_);
        return data_.count(key) > 0;
    }

    void clear() {
        std::lock_guard lock(mu_);
        data_.clear();
    }

private:
    std::string id_;
    mutable std::mutex mu_;
    std::unordered_map<std::string, std::string> data_;
};

// ---------------------------------------------------------------------------
// ConcurrencyLimiter — counting semaphore for bounded request concurrency
// ---------------------------------------------------------------------------
class ConcurrencyLimiter {
public:
    explicit ConcurrencyLimiter(std::size_t max_concurrent)
        : max_(max_concurrent), current_(0), closed_(false) {}

    // Block until a slot is available. Returns false if closed.
    bool acquire() {
        std::unique_lock lock(mu_);
        cv_.wait(lock, [this] { return closed_ || current_ < max_; });
        if (closed_) return false;
        ++current_;
        return true;
    }

    // Try to acquire with timeout. Returns false if timed out or closed.
    template <typename Rep, typename Period>
    bool try_acquire(const std::chrono::duration<Rep, Period> &timeout) {
        std::unique_lock lock(mu_);
        bool ok = cv_.wait_for(lock, timeout,
                               [this] { return closed_ || current_ < max_; });
        if (!ok || closed_) return false;
        ++current_;
        return true;
    }

    void release() {
        {
            std::lock_guard lock(mu_);
            if (current_ > 0) --current_;
        }
        cv_.notify_one();
    }

    // Close the limiter: all waiting and future acquire() calls return false.
    void close() {
        std::lock_guard lock(mu_);
        closed_ = true;
        cv_.notify_all();
    }

    std::size_t current_count() const {
        std::lock_guard lock(mu_);
        return current_;
    }

    std::size_t max_concurrent() const { return max_; }

    bool is_closed() const {
        std::lock_guard lock(mu_);
        return closed_;
    }

private:
    mutable std::mutex mu_;
    std::condition_variable cv_;
    const std::size_t max_;
    std::size_t current_;
    bool closed_;
};

// ---------------------------------------------------------------------------
// RequestTracker — tracks in-flight request count; drain() waits for zero
// ---------------------------------------------------------------------------
class RequestTracker {
public:
    void enter() {
        std::lock_guard lock(mu_);
        ++in_flight_;
    }

    void leave() {
        {
            std::lock_guard lock(mu_);
            if (in_flight_ > 0) --in_flight_;
        }
        cv_.notify_all();
    }

    std::size_t in_flight() const {
        std::lock_guard lock(mu_);
        return in_flight_;
    }

    // Block until all in-flight requests complete.
    void drain() {
        std::unique_lock lock(mu_);
        cv_.wait(lock, [this] { return in_flight_ == 0; });
    }

    // Drain with timeout; returns true if drained in time.
    template <typename Rep, typename Period>
    bool drain(const std::chrono::duration<Rep, Period> &timeout) {
        std::unique_lock lock(mu_);
        return cv_.wait_for(lock, timeout, [this] { return in_flight_ == 0; });
    }

private:
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::size_t in_flight_ = 0;
};

// ---------------------------------------------------------------------------
// ScopedRequest — RAII guard: holds one concurrency slot + one tracker entry
// ---------------------------------------------------------------------------
class ScopedRequest {
public:
    ScopedRequest(const ScopedRequest &) = delete;
    ScopedRequest &operator=(const ScopedRequest &) = delete;

    ScopedRequest(ScopedRequest &&other) noexcept
        : limiter_(other.limiter_), tracker_(other.tracker_),
          scope_(std::move(other.scope_)), active_(other.active_) {
        other.active_ = false;
    }

    ~ScopedRequest() { release(); }

    RequestScope &scope() { return *scope_; }
    const RequestScope &scope() const { return *scope_; }
    bool active() const { return active_; }

    // Explicit early release (idempotent).
    void release() {
        if (!active_) return;
        active_ = false;
        if (tracker_) tracker_->leave();
        if (limiter_) limiter_->release();
    }

private:
    friend class WorkerLifecycle;

    ScopedRequest(ConcurrencyLimiter *limiter, RequestTracker *tracker,
                  std::shared_ptr<RequestScope> scope)
        : limiter_(limiter), tracker_(tracker),
          scope_(std::move(scope)), active_(true) {}

    ConcurrencyLimiter *limiter_;
    RequestTracker *tracker_;
    std::shared_ptr<RequestScope> scope_;
    bool active_;
};

// ---------------------------------------------------------------------------
// WorkerLifecycle — composes limiter + tracker; orchestrates request lifecycle
// ---------------------------------------------------------------------------
class WorkerLifecycle {
public:
    explicit WorkerLifecycle(std::size_t max_concurrent = 256)
        : limiter_(max_concurrent) {}

    // Acquire a request slot; blocks until available or limiter is closed.
    // Returns nullopt if the lifecycle has been shut down.
    std::optional<ScopedRequest> acquire(const std::string &request_id = "") {
        if (!limiter_.acquire()) return std::nullopt;
        tracker_.enter();
        auto scope = std::make_shared<RequestScope>(
            request_id.empty() ? next_id() : request_id);
        return ScopedRequest(&limiter_, &tracker_, std::move(scope));
    }

    // Try to acquire with a timeout. Returns nullopt on timeout or close.
    template <typename Rep, typename Period>
    std::optional<ScopedRequest> try_acquire(
        const std::chrono::duration<Rep, Period> &timeout,
        const std::string &request_id = "") {
        if (!limiter_.try_acquire(timeout)) return std::nullopt;
        tracker_.enter();
        auto scope = std::make_shared<RequestScope>(
            request_id.empty() ? next_id() : request_id);
        return ScopedRequest(&limiter_, &tracker_, std::move(scope));
    }

    // Drain — wait until all in-flight requests finish.
    void drain() { tracker_.drain(); }

    template <typename Rep, typename Period>
    bool drain(const std::chrono::duration<Rep, Period> &timeout) {
        return tracker_.drain(timeout);
    }

    // Shutdown — close limiter (reject new requests) then drain existing ones.
    void shutdown() {
        limiter_.close();
        tracker_.drain();
    }

    std::size_t in_flight()         const { return tracker_.in_flight(); }
    std::size_t max_concurrent()    const { return limiter_.max_concurrent(); }
    std::size_t current_concurrent() const { return limiter_.current_count(); }
    bool        is_closed()         const { return limiter_.is_closed(); }

private:
    std::string next_id() {
        return "req-" + std::to_string(++counter_);
    }

    ConcurrencyLimiter limiter_;
    RequestTracker tracker_;
    std::atomic<uint64_t> counter_{0};
};

} // namespace caramel::http
