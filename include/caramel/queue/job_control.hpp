// include/caramel/queue/job_control.hpp
// Job control: retry/backoff, unique jobs, rate limiting, cancellation
#pragma once
#include <caramel/queue/queue.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// RetryPolicy — configure retry behaviour on a per-job basis
// ---------------------------------------------------------------------------
struct RetryPolicy {
    int     max_tries   = 1;             // total attempts (1 = no retry)
    int64_t backoff     = 0;             // fixed backoff seconds (0 = none)
    std::vector<int64_t> backoff_steps;  // per-attempt backoff: [5, 10, 15, ...]

    int64_t backoff_for(int attempt) const {
        if (!backoff_steps.empty()) {
            std::size_t idx = static_cast<std::size_t>(attempt) < backoff_steps.size()
                              ? static_cast<std::size_t>(attempt) : backoff_steps.size() - 1;
            return backoff_steps[idx];
        }
        return backoff;
    }

    static RetryPolicy times(int n) { RetryPolicy p; p.max_tries = n; return p; }
    RetryPolicy &with_backoff(int64_t secs) { backoff = secs; return *this; }
    RetryPolicy &with_backoff(std::vector<int64_t> steps) {
        backoff_steps = std::move(steps); return *this;
    }
};

// ---------------------------------------------------------------------------
// RetryQueue — wraps an ArrayQueue; on job failure, re-queues if retries remain
// ---------------------------------------------------------------------------
struct RetryWorkerResult {
    int64_t processed  = 0;  // succeeded on any attempt
    int64_t failed     = 0;  // exhausted all retries
    int64_t retried    = 0;  // times a job was requeued for retry
};

class RetryWorker {
public:
    explicit RetryWorker(Queue &queue, RetryPolicy policy = {})
        : queue_(queue), policy_(std::move(policy)) {}

    RetryWorker &on_failure(
        std::function<void(const QueuePayload &, std::exception_ptr)> fn) {
        fail_handler_ = std::move(fn);
        return *this;
    }

    RetryWorker &on_retry(std::function<void(const QueuePayload &, int attempt)> fn) {
        retry_handler_ = std::move(fn);
        return *this;
    }

    // Drain the queue, retrying failed jobs in-place (all attempts for one job
    // before moving to the next).
    // sleeper can be injected for testing (replaces actual sleep).
    RetryWorkerResult run(const std::string &queue_name = std::string(Queue::DEFAULT_QUEUE),
                          int64_t max_jobs = -1,
                          std::function<void(int64_t)> sleeper = {}) {
        RetryWorkerResult result;
        int64_t processed = 0;

        while (max_jobs < 0 || processed < max_jobs) {
            auto payload = queue_.pop(queue_name);
            if (!payload) break;
            ++processed;

            const int effective_max = std::max(1, payload->max_tries > 1
                                               ? payload->max_tries : policy_.max_tries);
            run_with_retries(*payload, effective_max, result, sleeper);
        }
        return result;
    }

private:
    Queue &queue_;
    RetryPolicy policy_;
    std::function<void(const QueuePayload &, std::exception_ptr)> fail_handler_;
    std::function<void(const QueuePayload &, int attempt)>        retry_handler_;

    // Retry in-place (up to max_tries total attempts for this single payload).
    void run_with_retries(QueuePayload &payload, int max_tries,
                          RetryWorkerResult &result,
                          std::function<void(int64_t)> &sleeper) {
        for (;;) {
            std::exception_ptr ep;
            try {
                if (payload.handler) payload.handler();
                ++result.processed;
                return;
            } catch (...) {
                ep = std::current_exception();
            }

            ++payload.tries_so_far;
            if (payload.tries_so_far < max_tries) {
                ++result.retried;
                int64_t wait = policy_.backoff_for(payload.tries_so_far - 1);
                if (wait > 0 && sleeper) sleeper(wait);
                if (retry_handler_) {
                    try { retry_handler_(payload, payload.tries_so_far); } catch (...) {}
                }
                // loop again for next attempt
            } else {
                ++result.failed;
                if (fail_handler_) {
                    try { fail_handler_(payload, ep); } catch (...) {}
                }
                return;
            }
        }
    }
};

// ---------------------------------------------------------------------------
// UniqueJobKey — a job can provide a unique key; duplicates are rejected
// ---------------------------------------------------------------------------
class UniqueJobRegistry {
public:
    // Register a unique key; returns false if already registered
    bool acquire(const std::string &key) {
        std::lock_guard lock(mu_);
        return registered_.insert(key).second;
    }

    void release(const std::string &key) {
        std::lock_guard lock(mu_);
        registered_.erase(key);
    }

    bool is_registered(const std::string &key) const {
        std::lock_guard lock(mu_);
        return registered_.count(key) > 0;
    }

    void clear() {
        std::lock_guard lock(mu_);
        registered_.clear();
    }

private:
    mutable std::mutex mu_;
    std::unordered_set<std::string> registered_;
};

// ---------------------------------------------------------------------------
// UniqueQueue — wraps Queue; jobs with a unique_key() are deduplicated
// ---------------------------------------------------------------------------
// Usage:
//   UniqueQueue uq(queue, registry);
//   uq.push(job, "my-unique-key");  // rejected if same key already queued
// ---------------------------------------------------------------------------
class UniqueQueue {
public:
    UniqueQueue(Queue &queue, UniqueJobRegistry &reg)
        : queue_(queue), registry_(reg) {}

    // Push with explicit unique key; returns false if duplicate
    template <typename Job>
    bool push(Job &&job, const std::string &unique_key,
              const std::string &queue = std::string(Queue::DEFAULT_QUEUE)) {
        if (!registry_.acquire(unique_key)) return false;
        // Wrap handler to release key after execution
        auto reg_ptr = &registry_;
        auto inner   = [j = std::forward<Job>(job)]() mutable { j.handle(); };
        queue_.push_fn([inner = std::move(inner), reg_ptr, uk = unique_key]() mutable {
            try   { inner(); } catch (...) { reg_ptr->release(uk); throw; }
            reg_ptr->release(uk);
        }, queue, typeid(job).name());
        return true;
    }

    Queue &base() { return queue_; }

private:
    Queue &queue_;
    UniqueJobRegistry &registry_;
};

// ---------------------------------------------------------------------------
// RateLimiter — simple sliding-window counter per key
// ---------------------------------------------------------------------------
using Clock    = std::chrono::steady_clock;
using Duration = std::chrono::steady_clock::duration;

class RateLimiter {
public:
    struct Limit {
        int64_t  max_hits;        // maximum hits allowed
        Duration window;          // rolling window

        static Limit per_minute(int64_t n)  {
            return {n, std::chrono::minutes(1)};
        }
        static Limit per_second(int64_t n)  {
            return {n, std::chrono::seconds(1)};
        }
        static Limit per_hour(int64_t n) {
            return {n, std::chrono::hours(1)};
        }
    };

    explicit RateLimiter(Limit limit) : limit_(limit) {}

    // Attempt to consume one slot; returns true if allowed
    bool attempt(const std::string &key) {
        std::lock_guard lock(mu_);
        auto now = Clock::now();
        prune(key, now);
        auto &hits = hits_[key];
        if (static_cast<int64_t>(hits.size()) >= limit_.max_hits)
            return false;
        hits.push_back(now);
        return true;
    }

    // Available hits remaining for key
    int64_t remaining(const std::string &key) {
        std::lock_guard lock(mu_);
        prune(key, Clock::now());
        auto it = hits_.find(key);
        int64_t used = it == hits_.end() ? 0 : static_cast<int64_t>(it->second.size());
        return std::max<int64_t>(0, limit_.max_hits - used);
    }

    // Clear all hit records
    void clear() {
        std::lock_guard lock(mu_);
        hits_.clear();
    }

private:
    Limit limit_;
    mutable std::mutex mu_;
    std::unordered_map<std::string, std::vector<Clock::time_point>> hits_;

    void prune(const std::string &key, Clock::time_point now) {
        auto it = hits_.find(key);
        if (it == hits_.end()) return;
        auto &v = it->second;
        v.erase(std::remove_if(v.begin(), v.end(),
            [&](const Clock::time_point &t){ return (now - t) >= limit_.window; }),
            v.end());
    }
};

// ---------------------------------------------------------------------------
// CancellationToken — cancel a pending job before it runs
// ---------------------------------------------------------------------------
class CancellationToken {
public:
    void cancel()          { cancelled_.store(true); }
    bool is_cancelled()  const { return cancelled_.load(); }

private:
    std::atomic<bool> cancelled_{false};
};

// ---------------------------------------------------------------------------
// CancellableQueue — push jobs with cancellation tokens
// ---------------------------------------------------------------------------
class CancellableQueue {
public:
    explicit CancellableQueue(Queue &queue) : queue_(queue) {}

    // Returns a token that can be used to cancel the job before it runs
    std::shared_ptr<CancellationToken>
    push(std::function<void()> fn,
         const std::string &queue = std::string(Queue::DEFAULT_QUEUE)) {
        auto token = std::make_shared<CancellationToken>();
        queue_.push_fn([fn = std::move(fn), token]() mutable {
            if (!token->is_cancelled()) fn();
        }, queue);
        return token;
    }

private:
    Queue &queue_;
};

} // namespace caramel
