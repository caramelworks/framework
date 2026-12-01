// tests/process.cpp — unit tests for caramel Process abstraction
#include <caramel/process/process.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Tests using FakeProcess (no real processes spawned)
// ---------------------------------------------------------------------------

static void test_fake_basic() {
    std::cout << "--- FakeProcess basic ---\n";
    FakeProcess fp;
    fp.add("echo", ProcessResult{0, "hello\n", ""});
    Process::fake(&fp);

    auto r = Process::run("echo hello");
    require(r.successful(),             "fake: successful");
    require(r.output() == "hello\n",    "fake: output correct");
    require(r.exit_code() == 0,         "fake: exit_code 0");
    require(!r.failed(),                "fake: not failed");

    Process::fake(nullptr);
}

static void test_fake_failed() {
    std::cout << "--- FakeProcess failure ---\n";
    FakeProcess fp;
    fp.add("fail", ProcessResult{1, "", "error msg"});
    Process::fake(&fp);

    auto r = Process::run("fail cmd");
    require(r.failed(),                     "fake: failed=true");
    require(r.exit_code() == 1,             "fake: exit_code 1");
    require(r.error_output() == "error msg","fake: error_output");

    Process::fake(nullptr);
}

static void test_fake_throw_if_failed() {
    std::cout << "--- ProcessResult::throw_if_failed ---\n";
    FakeProcess fp;
    fp.add("ok",   ProcessResult{0, "out", ""});
    fp.add("fail", ProcessResult{2, "",    "err"});
    Process::fake(&fp);

    bool threw = false;
    try {
        Process::run("fail cmd").throw_if_failed();
    } catch (const ProcessFailedException &e) {
        threw = true;
        require(e.result().exit_code() == 2, "exception carries exit code");
    }
    require(threw, "throw_if_failed throws on failure");

    // No throw on success
    bool threw2 = false;
    try { Process::run("ok cmd").throw_if_failed(); }
    catch (...) { threw2 = true; }
    require(!threw2, "throw_if_failed doesn't throw on success");

    Process::fake(nullptr);
}

static void test_fake_assert_ran() {
    std::cout << "--- Process::assert_ran / assert_not_ran ---\n";
    FakeProcess fp;
    Process::fake(&fp);

    Process::run("git status");
    Process::assert_ran("git");

    bool threw = false;
    try { Process::assert_ran("npm"); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_ran throws when not run");

    Process::assert_not_ran("npm");
    bool threw2 = false;
    try { Process::assert_not_ran("git"); }
    catch (const std::logic_error &) { threw2 = true; }
    require(threw2, "assert_not_ran throws when was run");

    Process::fake(nullptr);
}

static void test_fake_multiple_patterns() {
    std::cout << "--- FakeProcess multiple patterns ---\n";
    FakeProcess fp;
    fp.add("ls",   ProcessResult{0, "file.txt\n", ""});
    fp.add("cat",  ProcessResult{0, "content\n", ""});
    fp.add("fail", ProcessResult{1, "",            "err"});
    Process::fake(&fp);

    require(Process::run("ls /tmp").output() == "file.txt\n", "ls matched");
    require(Process::run("cat /etc/hosts").output() == "content\n", "cat matched");
    require(Process::run("fail now").failed(),  "fail matched");

    // Unmatched → default success
    auto r = Process::run("unknown cmd");
    require(r.successful(), "unmatched → default success");

    Process::fake(nullptr);
}

static void test_fake_ran_history() {
    std::cout << "--- FakeProcess ran history ---\n";
    FakeProcess fp;
    Process::fake(&fp);

    Process::run("cmd1");
    Process::run("cmd2");
    Process::run("cmd1 again");

    require(fp.ran().size() == 3,          "3 commands recorded");
    require(fp.was_ran("cmd1"),            "cmd1 found");
    require(fp.was_ran("cmd2"),            "cmd2 found");
    require(!fp.was_ran("cmd3"),           "cmd3 not found");

    fp.reset();
    require(fp.ran().empty(), "reset clears history");

    Process::fake(nullptr);
}

static void test_trimmed_output() {
    std::cout << "--- ProcessResult::trimmed_output ---\n";
    FakeProcess fp;
    fp.add("x", ProcessResult{0, "hello\n", ""});
    Process::fake(&fp);
    auto r = Process::run("x");
    require(r.trimmed_output() == "hello", "trailing newline trimmed");
    Process::fake(nullptr);
}

// ---------------------------------------------------------------------------
// Real process tests (a few safe, portable commands)
// ---------------------------------------------------------------------------

static void test_real_echo() {
    std::cout << "--- Real process: echo ---\n";
    // These tests run only when faking is off
    auto r = Process::run("echo hello");
    require(r.successful(),              "real echo: successful");
    require(!r.output().empty(),         "real echo: has output");
    require(r.exit_code() == 0,          "real echo: exit 0");
}

static void test_real_false() {
    std::cout << "--- Real process: false (exit 1) ---\n";
    auto r = Process::run("false");
    require(r.failed(),         "false: failed");
    require(r.exit_code() != 0, "false: non-zero exit");
}

static void test_pending_path() {
    std::cout << "--- PendingProcess::path ---\n";
    // Run pwd in /tmp
    auto r = Process::command("pwd").path("/tmp").run();
    require(r.successful(), "pwd in /tmp: successful");
    require(r.output().find("tmp") != std::string::npos, "pwd output contains 'tmp'");
}

int main() {
    // Fake tests
    test_fake_basic();
    test_fake_failed();
    test_fake_throw_if_failed();
    test_fake_assert_ran();
    test_fake_multiple_patterns();
    test_fake_ran_history();
    test_trimmed_output();

    // Real process tests
    test_real_echo();
    test_real_false();
    test_pending_path();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
