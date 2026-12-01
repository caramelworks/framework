// tests/bus_batch.cpp — unit tests for JobChain and JobBatch
#include <caramel/bus/batch.hpp>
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

struct RecordJob {
    std::string name;
    std::vector<std::string> *log;
    void handle() { log->push_back(name); }
};

struct FailJob {
    void handle() { throw std::runtime_error("job failed"); }
};

// ---------------------------------------------------------------------------
// JobChain tests
// ---------------------------------------------------------------------------

static void test_chain_basic() {
    std::cout << "--- JobChain basic ---\n";
    std::vector<std::string> log;
    JobChain chain;
    chain.add(RecordJob{"a", &log})
         .add(RecordJob{"b", &log})
         .add(RecordJob{"c", &log});
    bool ok = chain.dispatch();
    require(ok, "chain succeeds");
    require(log.size() == 3, "3 jobs ran");
    require(log[0]=="a" && log[1]=="b" && log[2]=="c", "sequential order");
}

static void test_chain_abort_on_failure() {
    std::cout << "--- JobChain abort on failure ---\n";
    std::vector<std::string> log;
    bool caught = false;
    JobChain chain;
    chain.add(RecordJob{"a", &log})
         .add(FailJob{})
         .add(RecordJob{"b", &log})  // should NOT run
         .catch_([&caught](std::exception_ptr ep) {
             caught = true;
             try { std::rethrow_exception(ep); }
             catch (const std::runtime_error &) {}
         });
    bool ok = chain.dispatch();
    require(!ok,         "chain returns false on failure");
    require(caught,      "catch callback invoked");
    require(log.size()==1 && log[0]=="a", "only first job ran");
}

static void test_chain_finally() {
    std::cout << "--- JobChain finally ---\n";
    bool finally_called = false;
    JobChain chain;
    chain.then([]{ })
         .finally([&finally_called]{ finally_called = true; });
    chain.dispatch();
    require(finally_called, "finally called on success");

    finally_called = false;
    JobChain chain2;
    chain2.add(FailJob{})
          .catch_([](auto){})
          .finally([&finally_called]{ finally_called = true; });
    chain2.dispatch();
    require(finally_called, "finally called on failure");
}

static void test_chain_then_lambda() {
    std::cout << "--- JobChain then(lambda) ---\n";
    int x = 0;
    JobChain chain;
    chain.then([&x]{ x = 1; })
         .then([&x]{ x = 2; });
    chain.dispatch();
    require(x == 2, "last lambda ran and set x=2");
}

static void test_chain_job_count() {
    std::cout << "--- JobChain job_count ---\n";
    JobChain chain;
    require(chain.job_count() == 0, "empty chain count 0");
    chain.then([]{ }).then([]{ });
    require(chain.job_count() == 2, "chain count 2");
}

// ---------------------------------------------------------------------------
// JobBatch tests
// ---------------------------------------------------------------------------

static void test_batch_basic() {
    std::cout << "--- PendingBatch basic ---\n";
    std::vector<std::string> log;
    auto batch = PendingBatch{}
        .add(RecordJob{"a", &log})
        .add(RecordJob{"b", &log})
        .add(RecordJob{"c", &log})
        .dispatch();
    require(log.size() == 3,       "3 jobs ran");
    require(batch.total_jobs() == 3, "total_jobs is 3");
    require(batch.processed_jobs() == 3, "processed_jobs is 3");
    require(batch.pending_jobs() == 0,   "no pending jobs");
    require(!batch.has_failures(),       "no failures");
    require(batch.finished(),            "batch finished");
}

static void test_batch_then_callback() {
    std::cout << "--- PendingBatch then callback ---\n";
    bool then_called = false;
    auto batch = PendingBatch{}
        .add([]{ })
        .add([]{ })
        .then([&then_called](const JobBatch &b) {
            then_called = true;
            require(!b.has_failures(), "no failures in then");
        })
        .dispatch();
    require(then_called, "then called on success");
}

static void test_batch_catch_callback() {
    std::cout << "--- PendingBatch catch callback ---\n";
    bool catch_called = false;
    auto batch = PendingBatch{}
        .add([]{ })
        .add(FailJob{})
        .add([]{ })
        .catch_([&catch_called](const JobBatch &b) {
            catch_called = true;
            require(b.has_failures(), "has_failures in catch");
        })
        .dispatch();
    require(catch_called, "catch called on failure");
    require(batch.failed_jobs() == 1, "1 failed job");
    require(batch.processed_jobs() == 3, "all 3 processed");
    // then should NOT be called
}

static void test_batch_then_not_called_on_failure() {
    std::cout << "--- PendingBatch then not called on failure ---\n";
    bool then_called = false;
    PendingBatch{}
        .add(FailJob{})
        .then([&then_called](const JobBatch &) { then_called = true; })
        .catch_([](const JobBatch &){})
        .dispatch();
    require(!then_called, "then not called when batch has failures");
}

static void test_batch_finally() {
    std::cout << "--- PendingBatch finally ---\n";
    bool finally_called = false;
    PendingBatch{}
        .add([]{ })
        .finally([&finally_called](const JobBatch &) { finally_called = true; })
        .dispatch();
    require(finally_called, "finally called on success");

    finally_called = false;
    PendingBatch{}
        .add(FailJob{})
        .catch_([](const JobBatch &){})
        .finally([&finally_called](const JobBatch &) { finally_called = true; })
        .dispatch();
    require(finally_called, "finally called on failure");
}

static void test_batch_progress() {
    std::cout << "--- JobBatch progress ---\n";
    auto batch = PendingBatch{}
        .add([]{ }).add([]{ }).add([]{ }).add([]{ })
        .dispatch();
    require(batch.progress() == 1.0, "progress is 1.0 after completion");
}

static void test_batch_has_id() {
    std::cout << "--- JobBatch has ID ---\n";
    auto batch = PendingBatch{}.add([]{ }).dispatch();
    require(!batch.id().empty(), "batch has non-empty id");
    require(batch.id().starts_with("batch-"), "id starts with 'batch-'");
}

static void test_batch_multiple_failures() {
    std::cout << "--- PendingBatch multiple failures ---\n";
    int catch_count = 0;
    auto batch = PendingBatch{}
        .add(FailJob{})
        .add([]{ })
        .add(FailJob{})
        .catch_([&catch_count](const JobBatch &b) {
            catch_count++;
            require(b.failed_jobs() == 2, "2 failed jobs");
        })
        .dispatch();
    require(catch_count == 1, "catch called once");
}

static void test_bus_chaining_dispatch_chain() {
    std::cout << "--- BusChaining::dispatch_chain ---\n";
    std::vector<std::string> log;
    bool ok = BusChaining::dispatch_chain(
        RecordJob{"x", &log},
        RecordJob{"y", &log}
    );
    require(ok, "dispatch_chain succeeds");
    require(log.size() == 2, "2 jobs ran");
}

static void test_empty_batch() {
    std::cout << "--- Empty batch ---\n";
    bool then_called = false;
    auto batch = PendingBatch{}
        .then([&then_called](const JobBatch &) { then_called = true; })
        .dispatch();
    require(batch.total_jobs() == 0, "empty batch has 0 total");
    require(then_called, "then called on empty batch (no failures)");
}

int main() {
    // Chain tests
    test_chain_basic();
    test_chain_abort_on_failure();
    test_chain_finally();
    test_chain_then_lambda();
    test_chain_job_count();

    // Batch tests
    test_batch_basic();
    test_batch_then_callback();
    test_batch_catch_callback();
    test_batch_then_not_called_on_failure();
    test_batch_finally();
    test_batch_progress();
    test_batch_has_id();
    test_batch_multiple_failures();
    test_bus_chaining_dispatch_chain();
    test_empty_batch();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
