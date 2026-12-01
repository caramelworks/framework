// tests/console_testing.cpp — unit tests for CommandTester and CommandResult
#include <caramel/testing/console.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel::testing;
using namespace caramel::console;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Concrete commands for testing
// ---------------------------------------------------------------------------

struct HelloCommand : Command {
    std::string name()        const override { return "hello"; }
    std::string description() const override { return "Say hello"; }
    int handle() override {
        line("Hello, World!");
        info("Done.");
        return 0;
    }
};

struct FailingCommand : Command {
    std::string name()        const override { return "fail"; }
    std::string description() const override { return "Always fails"; }
    int handle() override {
        error("Something went wrong");
        return 1;
    }
};

struct GreetCommand : Command {
    std::string greeting;
    std::string target;
    bool loud{false};

    std::string name()        const override { return "greet"; }
    std::string description() const override { return "Greet someone"; }

    void setup(CommandDef &def) override {
        def.add_argument("target", target, "Who to greet").optional("World");
        def.add_option("--greeting,-g", greeting, "Greeting word", "Hello");
        def.add_flag("--loud,-L", loud, "UPPERCASE output");
    }

    int handle() override {
        std::string msg = greeting + ", " + target + "!";
        if (loud) {
            for (auto &c : msg) c = static_cast<char>(std::toupper(c));
        }
        line(msg);
        return 0;
    }
};

struct PromptCommand : Command {
    std::string name()        const override { return "prompt"; }
    std::string description() const override { return "Prompts for name"; }
    int handle() override {
        std::string nm = ask("What is your name?", "Guest");
        line("Hello, " + nm + "!");
        return 0;
    }
};

struct ThrowingCommand : Command {
    std::string name()        const override { return "throw"; }
    std::string description() const override { return "Throws an exception"; }
    int handle() override {
        throw std::runtime_error("command failed badly");
    }
};

struct TableCommand : Command {
    std::string name()        const override { return "table"; }
    std::string description() const override { return "Renders a table"; }
    int handle() override {
        table({"Name", "Score"}, {{"Alice", "100"}, {"Bob", "90"}});
        return 0;
    }
};

// ---------------------------------------------------------------------------

static void test_basic_output_capture() {
    std::cout << "--- CommandTester basic capture ---\n";
    CommandTester tester;
    auto result = tester.run<HelloCommand>();

    require(result.ok(),                                   "exit code 0");
    require(result.exit_code() == 0,                       "exit_code() == 0");
    require(result.output().find("Hello, World!") != std::string::npos, "output: hello");
    require(result.output().find("Done.") != std::string::npos,         "output: done");
}

static void test_assert_ok() {
    std::cout << "--- assert_ok ---\n";
    CommandTester tester;
    auto result = tester.run<HelloCommand>();
    result.assert_ok();
    result.assert_exit_code(0);
    require(true, "assert_ok passes");
}

static void test_assert_failed() {
    std::cout << "--- assert_failed ---\n";
    CommandTester tester;
    auto result = tester.run<FailingCommand>();
    result.assert_failed();
    result.assert_exit_code(1);
    require(!result.ok(),   "failed result: ok() == false");
    require(result.exit_code() == 1, "exit_code == 1");
}

static void test_assert_output_contains() {
    std::cout << "--- assert_output_contains ---\n";
    CommandTester tester;
    auto result = tester.run<HelloCommand>();
    result.assert_output_contains("Hello");
    result.assert_output_contains("World");
    result.assert_output_missing("Error");
    require(true, "output assertions pass");
}

static void test_assert_failed_command_stderr() {
    std::cout << "--- FailingCommand stderr ---\n";
    CommandTester tester;
    auto result = tester.run<FailingCommand>();
    // error() output goes to stderr
    result.assert_output_contains("Something went wrong");
    require(true, "error output captured");
}

static void test_greet_command_defaults() {
    std::cout << "--- GreetCommand defaults ---\n";
    CommandTester tester;
    auto result = tester.run_with_args<GreetCommand>({});
    result.assert_ok();
    result.assert_output_contains("Hello, World!");
    require(true, "greet with defaults");
}

static void test_greet_command_with_args() {
    std::cout << "--- GreetCommand with args ---\n";
    CommandTester tester;
    auto result = tester.run_with_args<GreetCommand>({"Alice"});
    result.assert_ok();
    result.assert_output_contains("Hello, Alice!");
    require(true, "greet with positional arg");
}

static void test_greet_command_with_option() {
    std::cout << "--- GreetCommand with option ---\n";
    CommandTester tester;
    auto result = tester.run_with_args<GreetCommand>({"--greeting", "Hi", "Bob"});
    result.assert_ok();
    result.assert_output_contains("Hi, Bob!");
    require(true, "greet with --greeting option");
}

static void test_greet_command_with_flag() {
    std::cout << "--- GreetCommand with --loud flag ---\n";
    CommandTester tester;
    auto result = tester.run_with_args<GreetCommand>({"--loud", "Eve"});
    result.assert_ok();
    result.assert_output_contains("HELLO, EVE!");
    result.assert_output_missing("Hello, Eve!"); // lowercase should not appear
    require(true, "greet with --loud flag");
}

static void test_prompt_command() {
    std::cout << "--- PromptCommand with stdin ---\n";
    CommandTester tester;
    auto result = tester.with_stdin("Alice\n").run<PromptCommand>();
    result.assert_ok();
    result.assert_output_contains("Hello, Alice!");
    require(true, "prompt reads from stdin");
}

static void test_prompt_default() {
    std::cout << "--- PromptCommand default value ---\n";
    CommandTester tester;
    auto result = tester.with_stdin("\n").run<PromptCommand>();
    result.assert_ok();
    result.assert_output_contains("Hello, Guest!"); // default
    require(true, "prompt uses default on empty input");
}

static void test_throwing_command() {
    std::cout << "--- ThrowingCommand exception handling ---\n";
    CommandTester tester;
    auto result = tester.run<ThrowingCommand>();
    result.assert_failed();
    result.assert_output_contains("command failed badly");
    require(result.exit_code() != 0, "exception → non-zero exit code");
}

static void test_table_command() {
    std::cout << "--- TableCommand output ---\n";
    CommandTester tester;
    auto result = tester.run<TableCommand>();
    result.assert_ok();
    result.assert_output_contains("Name");
    result.assert_output_contains("Score");
    result.assert_output_contains("Alice");
    result.assert_output_contains("Bob");
    result.assert_output_contains("100");
    require(true, "table rendered in output");
}

static void test_pending_command_fluent() {
    std::cout << "--- PendingCommand fluent builder ---\n";
    CommandTester tester;
    PendingCommand<GreetCommand> pending(tester);
    auto result = pending
        .with_argument("Charlie")
        .with_option("--greeting", "Hey")
        .run();
    result.assert_ok();
    result.assert_output_contains("Hey, Charlie!");
    require(true, "PendingCommand fluent API");
}

static void test_pending_command_with_flag() {
    std::cout << "--- PendingCommand with flag ---\n";
    CommandTester tester;
    PendingCommand<GreetCommand> pending(tester);
    auto result = pending.with_flag("--loud").with_argument("Dave").run();
    result.assert_ok();
    result.assert_output_contains("HELLO, DAVE!");
    require(true, "PendingCommand with flag");
}

static void test_call_instance() {
    std::cout << "--- CommandTester::call with instance ---\n";
    CommandTester tester;
    HelloCommand cmd;
    auto result = tester.call(cmd);
    result.assert_ok();
    result.assert_output_contains("Hello, World!");
    require(true, "call with existing instance");
}

static void test_assert_exit_code_throws() {
    std::cout << "--- assert_exit_code throws on mismatch ---\n";
    CommandTester tester;
    auto result = tester.run<HelloCommand>();
    bool threw = false;
    try { result.assert_exit_code(99); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_exit_code throws for wrong code");
}

static void test_assert_output_missing_throws() {
    std::cout << "--- assert_output_missing throws on match ---\n";
    CommandTester tester;
    auto result = tester.run<HelloCommand>();
    bool threw = false;
    try { result.assert_output_missing("Hello"); } // should throw
    catch (const std::logic_error &) { threw = true; }
    require(threw, "assert_output_missing throws when found");
}

static void test_stdout_stderr_separate() {
    std::cout << "--- Stdout/stderr separation ---\n";
    CommandTester tester;
    auto result = tester.run<FailingCommand>();
    // error() writes to stderr sink; info/line to stdout sink
    result.assert_stderr_contains("Something went wrong");
    require(true, "stderr captured separately");
}

int main() {
    test_basic_output_capture();
    test_assert_ok();
    test_assert_failed();
    test_assert_output_contains();
    test_assert_failed_command_stderr();

    test_greet_command_defaults();
    test_greet_command_with_args();
    test_greet_command_with_option();
    test_greet_command_with_flag();

    test_prompt_command();
    test_prompt_default();
    test_throwing_command();
    test_table_command();

    test_pending_command_fluent();
    test_pending_command_with_flag();
    test_call_instance();

    test_assert_exit_code_throws();
    test_assert_output_missing_throws();
    test_stdout_stderr_separate();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
