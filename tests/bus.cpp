// tests/bus.cpp — unit tests for caramel command bus dispatcher
#include <caramel/bus/dispatcher.hpp>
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

struct SendEmail {
    std::string to;
    bool *fired;
    void handle() { *fired = true; }
};

struct LogMessage {
    std::string text;
    std::vector<std::string> *log;
    void handle() { log->push_back(text); }
};

// ---------------------------------------------------------------------------

static void test_dispatch_lambda() {
    std::cout << "--- Dispatcher::dispatch lambda ---\n";
    Dispatcher d;
    int called = 0;
    d.dispatch([&]{ ++called; });
    require(called == 1, "lambda dispatched once");
    d.dispatch([&]{ ++called; });
    require(called == 2, "lambda dispatched second time");
}

static void test_dispatch_job() {
    std::cout << "--- Dispatcher::dispatch_job ---\n";
    Dispatcher d;
    bool fired = false;
    d.dispatch_job(SendEmail{"alice@example.com", &fired});
    require(fired, "SendEmail::handle called");
}

static void test_pipeline_middleware() {
    std::cout << "--- Dispatcher pipeline middleware ---\n";
    Dispatcher d;
    std::vector<std::string> trace;

    d.pipe([&trace](std::function<void()> next) {
        trace.push_back("mw1-before");
        next();
        trace.push_back("mw1-after");
    });
    d.pipe([&trace](std::function<void()> next) {
        trace.push_back("mw2-before");
        next();
        trace.push_back("mw2-after");
    });

    d.dispatch([&trace]{ trace.push_back("job"); });

    require(trace.size() == 5,            "5 trace entries");
    require(trace[0] == "mw1-before",    "mw1-before first");
    require(trace[1] == "mw2-before",    "mw2-before second");
    require(trace[2] == "job",           "job third");
    require(trace[3] == "mw2-after",     "mw2-after fourth");
    require(trace[4] == "mw1-after",     "mw1-after fifth");
}

static void test_handler_map() {
    std::cout << "--- Dispatcher handler map ---\n";
    Dispatcher d;
    std::vector<std::string> log;

    d.map<LogMessage>([&log](const LogMessage &m){ log.push_back(m.text); });

    d.dispatch_via_map(LogMessage{"hello", nullptr});
    d.dispatch_via_map(LogMessage{"world", nullptr});

    require(log.size() == 2,       "two messages dispatched");
    require(log[0] == "hello",     "first message");
    require(log[1] == "world",     "second message");
}

static void test_handler_map_missing() {
    std::cout << "--- Dispatcher handler map missing ---\n";
    Dispatcher d;
    bool threw = false;
    try { d.dispatch_via_map(SendEmail{"x", nullptr}); }
    catch (const std::runtime_error &) { threw = true; }
    require(threw, "throws when no handler registered");
}

static void test_fake_dispatcher() {
    std::cout << "--- FakeDispatcher ---\n";
    FakeDispatcher fd;
    bool fired = false;
    fd.dispatch(SendEmail{"bob@example.com", &fired});
    require(!fired,                   "fake: job NOT actually run");
    require(fd.dispatched_count()==1, "fake: 1 record");
    require(fd.was_dispatched("SendEmail"), "fake: type recorded");
    require(!fd.was_dispatched("LogMessage"), "fake: other type absent");
}

static void test_fake_replay() {
    std::cout << "--- FakeDispatcher replay ---\n";
    FakeDispatcher fd;
    bool f1 = false, f2 = false;
    fd.dispatch(SendEmail{"a@b.com", &f1});
    fd.dispatch(SendEmail{"c@d.com", &f2});
    require(!f1 && !f2, "not fired before replay");
    fd.replay_all();
    require(f1 && f2, "both fired after replay");
}

static void test_fake_assert() {
    std::cout << "--- FakeDispatcher assert ---\n";
    FakeDispatcher fd;
    fd.dispatch(SendEmail{"x@y.com", nullptr});

    fd.assert_dispatched("SendEmail");

    bool threw = false;
    try { fd.assert_dispatched("LogMessage"); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_dispatched throws for missing");

    fd.assert_not_dispatched("LogMessage");
}

static void test_fake_assert_nothing() {
    std::cout << "--- FakeDispatcher assert_nothing_dispatched ---\n";
    FakeDispatcher fd;
    fd.assert_nothing_dispatched(); // should not throw

    fd.dispatch_fn([]{ }, "test-job");
    bool threw = false;
    try { fd.assert_nothing_dispatched(); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_nothing throws after dispatch");
}

static void test_fake_reset() {
    std::cout << "--- FakeDispatcher reset ---\n";
    FakeDispatcher fd;
    bool fired = false;
    fd.dispatch(SendEmail{"x@y.com", &fired});
    require(fd.dispatched_count() == 1, "1 before reset");
    fd.reset();
    require(fd.dispatched_count() == 0, "0 after reset");
}

static void test_multiple_jobs() {
    std::cout << "--- Multiple job types dispatched ---\n";
    Dispatcher d;
    std::vector<std::string> log;
    bool email_sent = false;

    d.dispatch_job(LogMessage{"entry1", &log});
    d.dispatch_job(LogMessage{"entry2", &log});
    d.dispatch_job(SendEmail{"alice@x.com", &email_sent});

    require(log.size() == 2,  "2 log entries");
    require(email_sent,       "email sent");
}

int main() {
    test_dispatch_lambda();
    test_dispatch_job();
    test_pipeline_middleware();
    test_handler_map();
    test_handler_map_missing();
    test_fake_dispatcher();
    test_fake_replay();
    test_fake_assert();
    test_fake_assert_nothing();
    test_fake_reset();
    test_multiple_jobs();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
