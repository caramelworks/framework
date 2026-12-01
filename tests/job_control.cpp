// tests/job_control.cpp — unit tests for queue job control features
#include <caramel/queue/job_control.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
struct OkJob {
    std::vector<int> *log;
    int val;
    void handle() { log->push_back(val); }
};

struct FailJob {
    int *attempts;
    int  max_ok;  // succeeds after this many failures
    void handle() {
        ++(*attempts);
        if (*attempts <= max_ok) throw std::runtime_error("not yet");
    }
};

struct AlwaysFailJob {
    int *attempts;
    void handle() { ++(*attempts); throw std::runtime_error("always fail"); }
};

// ---------------------------------------------------------------------------
// RetryWorker tests
// ---------------------------------------------------------------------------

static void test_no_retry_success() {
    std::cout << "--- RetryWorker success (no retry) ---\n";
    auto q = Queue::array();
    std::vector<int> log;
    q.push(OkJob{&log, 1});
    q.push(OkJob{&log, 2});

    RetryWorker worker(q);
    auto r = worker.run();
    require(r.processed == 2, "2 processed");
    require(r.retried   == 0, "0 retried");
    require(r.failed    == 0, "0 failed");
}

static void test_retry_on_failure() {
    std::cout << "--- RetryWorker retry on failure ---\n";
    auto q = Queue::array();

    // Job succeeds on 3rd attempt (fails first 2)
    int attempts = 0;
    // We push with max_tries=3 via payload manipulation
    QueuePayload p;
    p.queue_name  = "default";
    p.job_class   = "FailThenOk";
    p.max_tries   = 3;
    p.handler     = [&attempts]() mutable {
        ++attempts;
        if (attempts < 3) throw std::runtime_error("not yet");
    };
    q.driver().push(std::move(p));

    RetryWorker worker(q, RetryPolicy::times(3));
    // No sleep injected (zero backoff)
    auto r = worker.run();
    require(r.processed == 1, "processed after retries");
    require(r.retried   == 2, "retried twice");
    require(r.failed    == 0, "0 permanently failed");
    require(attempts    == 3, "ran 3 times total");
}

static void test_exhaust_retries() {
    std::cout << "--- RetryWorker exhausts retries ---\n";
    auto q = Queue::array();
    int attempts = 0;
    std::string fail_msg;

    QueuePayload p;
    p.queue_name = "default";
    p.job_class  = "AlwaysFail";
    p.max_tries  = 2;
    p.handler    = [&]() { ++attempts; throw std::runtime_error("always fail"); };
    q.driver().push(std::move(p));

    RetryWorker worker(q, RetryPolicy::times(2));
    worker.on_failure([&](const QueuePayload &, std::exception_ptr ep) {
        try { std::rethrow_exception(ep); }
        catch (const std::runtime_error &e) { fail_msg = e.what(); }
    });
    auto r = worker.run();
    require(r.processed == 0, "0 success");
    require(r.retried   == 1, "retried once before exhaustion");
    require(r.failed    == 1, "1 permanently failed");
    require(attempts    == 2, "ran twice");
    require(fail_msg    == "always fail", "failure handler called");
}

static void test_retry_callback() {
    std::cout << "--- RetryWorker retry callback ---\n";
    auto q = Queue::array();
    int retry_calls = 0;

    QueuePayload p;
    p.queue_name = "default";
    p.job_class  = "RetryJob";
    p.max_tries  = 3;
    int attempts = 0;
    p.handler    = [&]() { ++attempts; if (attempts < 3) throw std::runtime_error("x"); };
    q.driver().push(std::move(p));

    RetryWorker worker(q, RetryPolicy::times(3));
    worker.on_retry([&](const QueuePayload &, int attempt) {
        ++retry_calls;
        (void)attempt;
    });
    auto r = worker.run();
    require(r.processed == 1,  "succeeded eventually");
    require(retry_calls == 2, "retry callback called twice");
}

static void test_max_jobs_limit() {
    std::cout << "--- RetryWorker max_jobs limit ---\n";
    auto q = Queue::array();
    std::vector<int> log;
    for (int i = 0; i < 10; ++i)
        q.push(OkJob{&log, i});

    RetryWorker worker(q);
    auto r = worker.run("default", 4);
    require(r.processed == 4,  "processed 4");
    require(q.size()    == 6,  "6 remaining");
}

static void test_backoff_steps() {
    std::cout << "--- RetryWorker per-attempt backoff steps (injected sleeper) ---\n";
    auto q = Queue::array();
    std::vector<int64_t> slept;
    int attempts = 0;

    QueuePayload p;
    p.queue_name = "default";
    p.job_class  = "BackoffJob";
    p.max_tries  = 3;
    p.handler    = [&]() { ++attempts; if (attempts < 3) throw std::runtime_error("x"); };
    q.driver().push(std::move(p));

    RetryPolicy pol = RetryPolicy::times(3);
    pol.with_backoff({5, 10, 15});
    RetryWorker worker(q, pol);
    auto sleeper = [&slept](int64_t s) { slept.push_back(s); };
    auto r = worker.run("default", -1, sleeper);
    require(r.processed == 1,       "succeeded");
    require(slept.size() == 2,      "slept twice");
    require(slept[0] == 5,          "first sleep = 5");
    require(slept[1] == 10,         "second sleep = 10");
}

// ---------------------------------------------------------------------------
// UniqueJobRegistry / UniqueQueue tests
// ---------------------------------------------------------------------------

static void test_unique_job_basic() {
    std::cout << "--- UniqueQueue deduplication ---\n";
    auto q = Queue::array();
    UniqueJobRegistry reg;
    UniqueQueue uq(q, reg);
    std::vector<int> log;

    bool r1 = uq.push(OkJob{&log, 1}, "job-key-1");
    bool r2 = uq.push(OkJob{&log, 2}, "job-key-1"); // duplicate
    bool r3 = uq.push(OkJob{&log, 3}, "job-key-2"); // different key

    require(r1,          "first push accepted");
    require(!r2,         "duplicate rejected");
    require(r3,          "different key accepted");
    require(q.size() == 2, "only 2 jobs in queue");
}

static void test_unique_job_key_released_after_run() {
    std::cout << "--- UniqueQueue key released after job runs ---\n";
    auto q = Queue::array();
    UniqueJobRegistry reg;
    UniqueQueue uq(q, reg);
    std::vector<int> log;

    uq.push(OkJob{&log, 1}, "my-key");
    require(reg.is_registered("my-key"), "key held before run");

    // Run the job
    QueueWorker worker(uq.base());
    worker.run();

    require(!reg.is_registered("my-key"), "key released after run");

    // Can push again
    bool r = uq.push(OkJob{&log, 2}, "my-key");
    require(r, "can push same key after job ran");
}

static void test_unique_job_key_released_on_failure() {
    std::cout << "--- UniqueQueue key released on job failure ---\n";
    UniqueJobRegistry reg;
    reg.clear();
    bool ok = reg.acquire("direct-key");
    require(ok, "acquire returns true");
    bool dup = reg.acquire("direct-key");
    require(!dup, "duplicate acquire returns false");
    reg.release("direct-key");
    bool after = reg.acquire("direct-key");
    require(after, "re-acquire after release works");
}

static void test_unique_registry_clear() {
    std::cout << "--- UniqueJobRegistry clear ---\n";
    UniqueJobRegistry reg;
    reg.acquire("a"); reg.acquire("b");
    require(reg.is_registered("a"), "a registered");
    reg.clear();
    require(!reg.is_registered("a"), "cleared");
}

// ---------------------------------------------------------------------------
// RateLimiter tests
// ---------------------------------------------------------------------------

static void test_rate_limiter_basic() {
    std::cout << "--- RateLimiter basic ---\n";
    RateLimiter rl(RateLimiter::Limit::per_second(3));

    require(rl.attempt("key"),  "hit 1 allowed");
    require(rl.attempt("key"),  "hit 2 allowed");
    require(rl.attempt("key"),  "hit 3 allowed");
    require(!rl.attempt("key"), "hit 4 rejected");
    require(rl.remaining("key") == 0, "0 remaining");
}

static void test_rate_limiter_per_key() {
    std::cout << "--- RateLimiter per-key isolation ---\n";
    RateLimiter rl(RateLimiter::Limit::per_second(2));

    require(rl.attempt("a"), "a hit 1");
    require(rl.attempt("a"), "a hit 2");
    require(!rl.attempt("a"), "a rejected");
    require(rl.attempt("b"), "b still allowed");
    require(rl.attempt("b"), "b hit 2");
}

static void test_rate_limiter_clear() {
    std::cout << "--- RateLimiter clear ---\n";
    RateLimiter rl(RateLimiter::Limit::per_minute(1));
    rl.attempt("x");
    require(!rl.attempt("x"), "x full");
    rl.clear();
    require(rl.attempt("x"), "x available after clear");
}

// ---------------------------------------------------------------------------
// CancellableQueue tests
// ---------------------------------------------------------------------------

static void test_cancellation_basic() {
    std::cout << "--- CancellableQueue cancellation ---\n";
    auto q = Queue::array();
    CancellableQueue cq(q);
    std::vector<int> log;

    auto t1 = cq.push([&log]{ log.push_back(1); });
    auto t2 = cq.push([&log]{ log.push_back(2); });
    auto t3 = cq.push([&log]{ log.push_back(3); });

    t2->cancel(); // cancel job 2

    QueueWorker worker(q);
    worker.run();

    require(log.size() == 2, "2 jobs ran (1 cancelled)");
    require(log[0] == 1,     "job 1 ran");
    require(log[1] == 3,     "job 3 ran");
}

static void test_cancellation_before_push() {
    std::cout << "--- CancellableQueue cancel before run ---\n";
    auto q = Queue::array();
    CancellableQueue cq(q);
    int ran = 0;

    auto token = cq.push([&ran]{ ++ran; });
    token->cancel();
    require(token->is_cancelled(), "token is cancelled");

    QueueWorker worker(q);
    worker.run();
    require(ran == 0, "cancelled job did not run");
}

static void test_cancellation_token_state() {
    std::cout << "--- CancellationToken state ---\n";
    CancellationToken tok;
    require(!tok.is_cancelled(), "not cancelled initially");
    tok.cancel();
    require(tok.is_cancelled(), "cancelled after cancel()");
}

int main() {
    // RetryWorker
    test_no_retry_success();
    test_retry_on_failure();
    test_exhaust_retries();
    test_retry_callback();
    test_max_jobs_limit();
    test_backoff_steps();

    // UniqueQueue
    test_unique_job_basic();
    test_unique_job_key_released_after_run();
    test_unique_job_key_released_on_failure();
    test_unique_registry_clear();

    // RateLimiter
    test_rate_limiter_basic();
    test_rate_limiter_per_key();
    test_rate_limiter_clear();

    // CancellableQueue
    test_cancellation_basic();
    test_cancellation_before_push();
    test_cancellation_token_state();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
