// tests/http_worker.cpp — unit tests for HTTP worker lifecycle management
#include <caramel/http/worker.hpp>
#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace caramel::http;
using namespace std::chrono_literals;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------

static void test_request_scope() {
    std::cout << "--- RequestScope ---\n";
    RequestScope scope("req-1");
    require(scope.id() == "req-1",    "id correct");
    require(!scope.has("key"),        "has: missing key false");

    scope.set("user", "alice");
    require(scope.has("user"),        "has: set key true");
    auto val = scope.get("user");
    require(val.has_value(),          "get: has value");
    require(*val == "alice",          "get: correct value");

    scope.set("user", "bob");
    require(*scope.get("user") == "bob", "overwrite value");

    scope.clear();
    require(!scope.has("user"),              "clear: key gone");
    require(!scope.get("user").has_value(), "clear: get nullopt");
}

static void test_concurrency_limiter_basic() {
    std::cout << "--- ConcurrencyLimiter basic ---\n";
    ConcurrencyLimiter limiter(3);
    require(limiter.max_concurrent() == 3, "max correct");
    require(limiter.current_count() == 0,  "initially 0");

    require(limiter.acquire(),             "first acquire ok");
    require(limiter.current_count() == 1,  "count 1");

    limiter.acquire();
    limiter.acquire();
    require(limiter.current_count() == 3,  "count 3 (at max)");

    // try_acquire with zero timeout should fail (at capacity)
    require(!limiter.try_acquire(0ms),     "try_acquire fails at capacity");

    limiter.release();
    require(limiter.current_count() == 2,  "count after release");
    limiter.release();
    limiter.release();
}

static void test_concurrency_limiter_try_acquire() {
    std::cout << "--- ConcurrencyLimiter try_acquire ---\n";
    ConcurrencyLimiter limiter(1);
    require(limiter.try_acquire(10ms),    "first try_acquire ok");
    require(limiter.current_count() == 1, "count 1");

    // second should time out
    auto t0 = std::chrono::steady_clock::now();
    bool timed_out = !limiter.try_acquire(25ms);
    auto elapsed = std::chrono::steady_clock::now() - t0;
    require(timed_out, "second try_acquire times out");
    require(elapsed >= 15ms, "waited at least 15ms");

    limiter.release();
    require(limiter.try_acquire(10ms), "try_acquire after release");
    limiter.release();
}

static void test_concurrency_limiter_unblock() {
    std::cout << "--- ConcurrencyLimiter unblock ---\n";
    ConcurrencyLimiter limiter(1);
    limiter.acquire();

    std::atomic<bool> acquired{false};
    std::thread waiter([&] {
        // This will block until release
        bool ok = limiter.acquire();
        if (ok) acquired = true;
    });

    std::this_thread::sleep_for(20ms);
    require(!acquired, "waiter still blocked");

    limiter.release(); // unblock
    waiter.join();
    require(acquired, "waiter unblocked after release");
    limiter.release();
}

static void test_concurrency_limiter_close() {
    std::cout << "--- ConcurrencyLimiter close ---\n";
    ConcurrencyLimiter limiter(2);
    limiter.close();

    require(!limiter.acquire(), "acquire returns false after close");
    require(limiter.is_closed(), "is_closed true");

    // close is idempotent
    limiter.close();
    require(limiter.is_closed(), "still closed");
}

static void test_concurrency_limiter_close_unblocks_waiters() {
    std::cout << "--- ConcurrencyLimiter close unblocks waiters ---\n";
    ConcurrencyLimiter limiter(1);
    limiter.acquire(); // fill it

    std::atomic<bool> done{false};
    std::atomic<bool> got_slot{false};
    std::thread waiter([&] {
        bool ok = limiter.acquire(); // should block then get false on close
        got_slot = ok;
        done = true;
    });

    std::this_thread::sleep_for(20ms);
    require(!done, "waiter still blocked");
    limiter.close();
    waiter.join();
    require(done, "waiter unblocked after close");
    require(!got_slot, "waiter got false (not a real slot)");
}

static void test_request_tracker_basic() {
    std::cout << "--- RequestTracker basic ---\n";
    RequestTracker tracker;
    require(tracker.in_flight() == 0, "initially 0");

    tracker.enter();
    tracker.enter();
    require(tracker.in_flight() == 2, "2 in flight");

    tracker.leave();
    require(tracker.in_flight() == 1, "1 in flight");

    tracker.leave();
    require(tracker.in_flight() == 0, "0 in flight");

    // drain should return immediately (already 0)
    bool drained = tracker.drain(1ms);
    require(drained, "drain immediately when 0");
}

static void test_request_tracker_drain() {
    std::cout << "--- RequestTracker drain ---\n";
    RequestTracker tracker;
    std::atomic<bool> done{false};

    tracker.enter();
    std::thread worker([&] {
        std::this_thread::sleep_for(30ms);
        tracker.leave();
        done = true;
    });

    bool ok = tracker.drain(500ms);
    require(ok,   "drain completed before timeout");
    require(done, "worker finished");
    worker.join();
}

static void test_request_tracker_drain_timeout() {
    std::cout << "--- RequestTracker drain timeout ---\n";
    RequestTracker tracker;
    tracker.enter(); // never leave

    bool drained = tracker.drain(20ms);
    require(!drained, "drain times out when in-flight > 0");
    require(tracker.in_flight() == 1, "still 1 in flight");
    tracker.leave();
}

static void test_scoped_request_raii() {
    std::cout << "--- ScopedRequest RAII ---\n";
    WorkerLifecycle lifecycle(5);

    {
        auto req = lifecycle.acquire("my-req");
        require(req.has_value(),                     "acquire returns value");
        require(lifecycle.in_flight() == 1,          "1 in flight");
        require(lifecycle.current_concurrent() == 1, "1 concurrent");

        require(req->scope().id() == "my-req",       "scope id matches");
        req->scope().set("ctx", "test-value");
        require(req->scope().get("ctx") ==
                std::optional<std::string>{"test-value"},
                "scope stores data");

        // move it
        ScopedRequest req2 = std::move(*req);
        require(req2.active(),   "moved-to req is active");
        require(!req->active(),  "moved-from req is inactive");
    } // req2 destructs → slot released

    require(lifecycle.in_flight() == 0,          "0 in flight after destruct");
    require(lifecycle.current_concurrent() == 0, "0 concurrent after destruct");
}

static void test_scoped_request_explicit_release() {
    std::cout << "--- ScopedRequest explicit release ---\n";
    WorkerLifecycle lifecycle(5);

    auto req = lifecycle.acquire();
    require(req.has_value(),             "acquired");
    require(lifecycle.in_flight() == 1, "1 in flight");

    req->release();
    require(lifecycle.in_flight() == 0, "0 after explicit release");

    // double-release is safe
    req->release();
    require(lifecycle.in_flight() == 0, "idempotent release");
}

static void test_worker_lifecycle_bounded() {
    std::cout << "--- WorkerLifecycle bounded concurrency ---\n";
    WorkerLifecycle lifecycle(2);

    auto r1 = lifecycle.acquire("r1");
    auto r2 = lifecycle.acquire("r2");
    require(lifecycle.current_concurrent() == 2, "2 at capacity");

    auto r3 = lifecycle.try_acquire(10ms);
    require(!r3.has_value(), "try_acquire fails at capacity");

    r1->release();

    auto r4 = lifecycle.try_acquire(100ms);
    require(r4.has_value(),              "try_acquire succeeds after release");
    require(lifecycle.current_concurrent() == 2, "back to 2");
}

static void test_worker_lifecycle_drain() {
    std::cout << "--- WorkerLifecycle::drain ---\n";
    WorkerLifecycle lifecycle(10);
    std::atomic<int> finished{0};

    std::atomic<int> acquired{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 5; ++i) {
        threads.emplace_back([&, i] {
            auto req = lifecycle.acquire("req-" + std::to_string(i));
            if (!req) return;
            ++acquired;
            std::this_thread::sleep_for(20ms);
            ++finished;
            // req destructs → slot released
        });
    }

    // Wait for all threads to acquire before draining
    while (acquired < 5) std::this_thread::sleep_for(1ms);

    bool ok = lifecycle.drain(2000ms);
    require(ok,              "drain completed in time");
    require(finished == 5,  "all 5 requests finished");
    require(lifecycle.in_flight() == 0, "0 in flight after drain");

    for (auto &t : threads) t.join();
}

static void test_worker_lifecycle_shutdown() {
    std::cout << "--- WorkerLifecycle::shutdown ---\n";
    WorkerLifecycle lifecycle(10);

    auto req = lifecycle.acquire();
    require(req.has_value(), "acquire before shutdown");

    std::atomic<bool> shutdown_done{false};
    std::thread shutdown_thread([&] {
        lifecycle.shutdown();
        shutdown_done = true;
    });

    // Let shutdown_thread start and block on drain
    std::this_thread::sleep_for(20ms);
    require(!shutdown_done, "shutdown blocked waiting for drain");

    req->release();
    shutdown_thread.join();

    require(shutdown_done,           "shutdown completed after release");
    require(lifecycle.is_closed(),   "lifecycle is closed");
    require(lifecycle.in_flight() == 0, "0 in flight");

    // New acquire should fail
    auto req2 = lifecycle.acquire();
    require(!req2.has_value(), "acquire fails after shutdown");
}

static void test_auto_id_generation() {
    std::cout << "--- Auto request ID generation ---\n";
    WorkerLifecycle lifecycle(10);

    auto r1 = lifecycle.acquire();
    auto r2 = lifecycle.acquire();

    require(r1.has_value() && r2.has_value(), "both acquired");
    require(!r1->scope().id().empty(),        "r1 has id");
    require(!r2->scope().id().empty(),        "r2 has id");
    require(r1->scope().id() != r2->scope().id(), "distinct IDs");
}

static void test_concurrent_acquire_release() {
    std::cout << "--- Concurrent acquire/release stress ---\n";
    WorkerLifecycle lifecycle(4);
    std::atomic<int> peak{0};
    std::atomic<int> concurrent{0};
    std::atomic<int> completed{0};

    std::vector<std::thread> threads;
    for (int i = 0; i < 12; ++i) {
        threads.emplace_back([&] {
            auto req = lifecycle.try_acquire(500ms);
            if (!req) return;
            int c = ++concurrent;
            if (c > peak) peak = c;
            std::this_thread::sleep_for(10ms);
            --concurrent;
            ++completed;
        });
    }

    for (auto &t : threads) t.join();
    require(peak <= 4,       "peak concurrency never exceeded 4");
    require(completed == 12, "all 12 tasks completed");
    require(lifecycle.in_flight() == 0, "clean state");
}

int main() {
    test_request_scope();
    test_concurrency_limiter_basic();
    test_concurrency_limiter_try_acquire();
    test_concurrency_limiter_unblock();
    test_concurrency_limiter_close();
    test_concurrency_limiter_close_unblocks_waiters();
    test_request_tracker_basic();
    test_request_tracker_drain();
    test_request_tracker_drain_timeout();
    test_scoped_request_raii();
    test_scoped_request_explicit_release();
    test_worker_lifecycle_bounded();
    test_worker_lifecycle_drain();
    test_worker_lifecycle_shutdown();
    test_auto_id_generation();
    test_concurrent_acquire_release();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
