// tests/queue.cpp — unit tests for Queue drivers and QueueWorker
#include <caramel/queue/queue.hpp>
#include <cassert>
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
// Concrete job structs
// ---------------------------------------------------------------------------

struct ProcessJob {
    std::string name;
    std::vector<std::string> *log;
    void handle() { log->push_back(name); }
};

struct FailJob {
    std::vector<std::string> *failed_log;
    void handle() { throw std::runtime_error("job failed"); }
};

// ---------------------------------------------------------------------------
// SyncQueue tests
// ---------------------------------------------------------------------------

static void test_sync_runs_immediately() {
    std::cout << "--- SyncQueue runs immediately ---\n";
    auto q = Queue::sync();
    std::vector<std::string> log;
    q.push(ProcessJob{"a", &log});
    q.push(ProcessJob{"b", &log});
    require(log.size() == 2, "sync: 2 jobs ran immediately");
    require(log[0]=="a" && log[1]=="b", "sync: order preserved");
}

static void test_sync_size_always_zero() {
    std::cout << "--- SyncQueue size is always 0 ---\n";
    auto q = Queue::sync();
    std::vector<std::string> log;
    q.push(ProcessJob{"x", &log});
    require(q.size() == 0, "sync: size always 0 (jobs run inline)");
}

static void test_sync_push_fn() {
    std::cout << "--- SyncQueue push_fn ---\n";
    auto q = Queue::sync();
    int x = 0;
    q.push_fn([&x]{ x = 42; });
    require(x == 42, "sync: push_fn lambda ran");
}

// ---------------------------------------------------------------------------
// ArrayQueue tests
// ---------------------------------------------------------------------------

static void test_array_buffers_jobs() {
    std::cout << "--- ArrayQueue buffers jobs ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    q.push(ProcessJob{"a", &log});
    q.push(ProcessJob{"b", &log});
    require(log.empty(),  "array: jobs NOT run on push");
    require(q.size() == 2, "array: 2 jobs queued");
}

static void test_array_pop() {
    std::cout << "--- ArrayQueue pop ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    q.push(ProcessJob{"first", &log});
    q.push(ProcessJob{"second", &log});

    auto p1 = q.pop();
    require(p1.has_value(), "pop: got first job");
    p1->handler();
    require(log.size() == 1 && log[0] == "first", "pop: first ran");

    auto p2 = q.pop();
    require(p2.has_value(), "pop: got second job");
    p2->handler();
    require(log[1] == "second", "pop: second ran");

    require(!q.pop().has_value(), "pop: empty after all jobs");
}

static void test_array_multiple_queues() {
    std::cout << "--- ArrayQueue multiple named queues ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    q.push(ProcessJob{"high-1", &log}, "high");
    q.push(ProcessJob{"low-1",  &log}, "low");
    q.push(ProcessJob{"high-2", &log}, "high");

    require(q.size("high") == 2, "2 jobs on high queue");
    require(q.size("low")  == 1, "1 job on low queue");
}

static void test_array_clear() {
    std::cout << "--- ArrayQueue clear ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    q.push(ProcessJob{"x", &log});
    q.push(ProcessJob{"y", &log});
    q.clear();
    require(q.size() == 0, "clear removes all jobs");
}

// ---------------------------------------------------------------------------
// QueueWorker tests
// ---------------------------------------------------------------------------

static void test_worker_processes_all() {
    std::cout << "--- QueueWorker processes all jobs ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    for (int i = 0; i < 5; ++i)
        q.push(ProcessJob{std::to_string(i), &log});

    QueueWorker worker(q);
    auto result = worker.run();
    require(result.processed == 5, "worker: 5 processed");
    require(result.failed    == 0, "worker: 0 failed");
    require(log.size() == 5,       "worker: all 5 ran");
}

static void test_worker_max_jobs() {
    std::cout << "--- QueueWorker max_jobs limit ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    for (int i = 0; i < 10; ++i)
        q.push(ProcessJob{std::to_string(i), &log});

    QueueWorker worker(q);
    auto result = worker.run(std::string(Queue::DEFAULT_QUEUE), 3);
    require(result.processed == 3, "worker: 3 processed with limit");
    require(q.size() == 7,         "worker: 7 remaining in queue");
}

static void test_worker_failure_handling() {
    std::cout << "--- QueueWorker failure handling ---\n";
    auto q = Queue::array();
    std::vector<std::string> log;
    std::vector<std::string> fail_log;

    q.push(ProcessJob{"ok-1", &log});
    q.push(FailJob{&fail_log});
    q.push(ProcessJob{"ok-2", &log});

    QueueWorker worker(q);
    worker.on_failure([&fail_log](const QueuePayload &, std::exception_ptr) {
        fail_log.push_back("caught");
    });

    auto result = worker.run();
    require(result.processed == 2, "worker: 2 succeeded");
    require(result.failed    == 1, "worker: 1 failed");
    require(!fail_log.empty(),     "worker: failure handler called");
    require(log.size() == 2,       "worker: 2 success jobs ran");
}

// ---------------------------------------------------------------------------
// FakeQueue tests
// ---------------------------------------------------------------------------

static void test_fake_queue_basic() {
    std::cout << "--- FakeQueue basic ---\n";
    FakeQueue fq;
    std::vector<std::string> log;
    fq.push(ProcessJob{"x", &log});  // captured but not replayed yet
    require(log.empty(),          "fake: job NOT run on push");
    require(fq.pushed_count()==1, "fake: 1 recorded");
}

static void test_fake_queue_replay() {
    std::cout << "--- FakeQueue replay ---\n";
    FakeQueue fq;
    std::vector<std::string> log;
    fq.push(ProcessJob{"a", &log});
    fq.push(ProcessJob{"b", &log});
    fq.replay_all();
    require(log.size() == 2, "replay: 2 jobs ran");
}

static void test_fake_queue_assert() {
    std::vector<std::string> log;
    std::cout << "--- FakeQueue assert ---\n";
    FakeQueue fq;
    fq.push(ProcessJob{"x", &log});

    fq.assert_pushed("ProcessJob");
    bool threw = false;
    try { fq.assert_pushed("MissingJob"); } catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_pushed throws for missing");

    fq.assert_not_pushed("MissingJob");
}

static void test_fake_queue_nothing_pushed() {
    std::vector<std::string> log;
    std::cout << "--- FakeQueue assert_nothing_pushed ---\n";
    FakeQueue fq;
    fq.assert_nothing_pushed();
    fq.push(ProcessJob{"x", &log});
    bool threw = false;
    try { fq.assert_nothing_pushed(); } catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_nothing throws after push");
}

static void test_fake_queue_reset() {
    std::vector<std::string> log;
    std::cout << "--- FakeQueue reset ---\n";
    FakeQueue fq;
    fq.push(ProcessJob{"x", &log});
    fq.reset();
    require(fq.pushed_count() == 0, "reset clears records");
}

int main() {
    // SyncQueue
    test_sync_runs_immediately();
    test_sync_size_always_zero();
    test_sync_push_fn();

    // ArrayQueue
    test_array_buffers_jobs();
    test_array_pop();
    test_array_multiple_queues();
    test_array_clear();

    // QueueWorker
    test_worker_processes_all();
    test_worker_max_jobs();
    test_worker_failure_handling();

    // FakeQueue
    test_fake_queue_basic();
    test_fake_queue_replay();
    test_fake_queue_assert();
    test_fake_queue_nothing_pushed();
    test_fake_queue_reset();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
