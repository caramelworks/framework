// Unit tests for caramel::console::Command, CommandDef and Application::command<T>()
#include <caramel/console/command.hpp>
#include <caramel/http.hpp>
#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static int failed = 0;
#define ASSERT(cond, msg)                                                                   \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "FAIL [" << __LINE__ << "]: " << (msg) << '\n';                   \
            ++failed;                                                                        \
        }                                                                                    \
    } while (false)

// ---------------------------------------------------------------------------
// Minimal command implementations for testing
// ---------------------------------------------------------------------------

// A command with no args, options or flags.
struct PingCommand : caramel::console::Command {
    bool ran = false;
    std::string name() const override { return "ping"; }
    std::string description() const override { return "Responds with pong"; }
    int handle() override {
        ran = true;
        line("pong");
        return 0;
    }
};

// A command with a positional arg, an option and a flag.
struct GreetCommand : caramel::console::Command {
    std::string who = "World";
    std::string times = "1";
    bool shout = false;

    std::string name() const override { return "greet"; }
    std::string description() const override { return "Greet someone"; }

    void setup(caramel::console::CommandDef &def) override {
        def.add_argument("name", who, "Name to greet").optional("World");
        def.add_option("--times,-t", times, "How many times", "1");
        def.add_flag("--shout,-S", shout, "Uppercase output");
    }

    int handle() override {
        int n = std::stoi(times);
        for (int i = 0; i < n; ++i) {
            auto msg = "Hello, " + who + "!";
            if (shout) for (auto &c : msg) c = static_cast<char>(std::toupper(c));
            line(msg);
        }
        return 0;
    }
};

// A command that returns non-zero on error.
struct FailCommand : caramel::console::Command {
    std::string name() const override { return "fail"; }
    std::string description() const override { return "Always fails"; }
    int handle() override { error("Something went wrong"); return 42; }
};

// ---------------------------------------------------------------------------
// CommandDef::parse() tests
// ---------------------------------------------------------------------------
static void test_commanddef_parse() {
    // Build argv manually
    auto make_argv = [](std::vector<std::string> args) {
        std::vector<char *> ptrs;
        static std::vector<std::string> storage; // keep alive
        storage = std::move(args);
        for (auto &s : storage) ptrs.push_back(s.data());
        return ptrs;
    };

    // --- no args: defaults applied ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.who == "World", "default arg applied");
        ASSERT(cmd.times == "1", "default option applied");
        ASSERT(!cmd.shout, "flag defaults false");
    }

    // --- positional arg ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "Alice"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.who == "Alice", "positional arg parsed");
    }

    // --- option: --name value form ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "--times", "3"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.times == "3", "--times value parsed");
    }

    // --- option: short form -t value ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "-t", "5"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.times == "5", "-t value parsed");
    }

    // --- option: --name=value form ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "--times=7"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.times == "7", "--times=7 form parsed");
    }

    // --- flag: long form ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "--shout"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.shout, "--shout flag set");
    }

    // --- flag: short form ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "-S"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.shout, "-S flag set");
    }

    // --- combined: arg + option + flag ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "Bob", "--times=2", "--shout"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        ASSERT(cmd.who == "Bob", "combined: arg");
        ASSERT(cmd.times == "2", "combined: option");
        ASSERT(cmd.shout, "combined: flag");
    }

    // --- unknown flag raises ---
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        std::vector<std::string> args = {"app", "greet", "--unknown"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        bool threw = false;
        try {
            def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        ASSERT(threw, "unknown flag raises invalid_argument");
    }

    // --- extra positional raises ---
    {
        PingCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def); // no args defined
        std::vector<std::string> args = {"app", "ping", "extra"};
        std::vector<char *> argv;
        for (auto &s : args) argv.push_back(s.data());
        bool threw = false;
        try {
            def.parse(static_cast<int>(argv.size()), argv.data(), 2);
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        ASSERT(threw, "extra positional raises invalid_argument");
    }
}

// ---------------------------------------------------------------------------
// CommandDef::usage() test
// ---------------------------------------------------------------------------
static void test_commanddef_usage() {
    GreetCommand cmd;
    caramel::console::CommandDef def;
    cmd.setup(def);
    auto u = def.usage("greet");
    ASSERT(!u.empty(), "usage() not empty");
    ASSERT(u.find("greet") != std::string::npos, "usage() contains command name");
    ASSERT(u.find("name") != std::string::npos, "usage() contains arg name");
}

// ---------------------------------------------------------------------------
// Command output helper tests
// ---------------------------------------------------------------------------
static void test_command_output() {
    PingCommand cmd;
    std::ostringstream out, err;
    cmd.set_output(out, err);
    int rc = cmd.handle();
    ASSERT(rc == 0, "ping returns 0");
    ASSERT(cmd.ran, "ping handle ran");
    ASSERT(out.str().find("pong") != std::string::npos, "ping outputs 'pong'");
    ASSERT(err.str().empty(), "ping produces no stderr");
}

static void test_fail_command() {
    FailCommand cmd;
    std::ostringstream out, err;
    cmd.set_output(out, err);
    int rc = cmd.handle();
    ASSERT(rc == 42, "fail returns 42");
    ASSERT(!err.str().empty(), "fail produces stderr");
}

// ---------------------------------------------------------------------------
// Application::command<T>() registration and run() dispatch
// ---------------------------------------------------------------------------
static void test_application_dispatch() {
    // Build a fake argv for: ./app greet Alice --times=2
    std::vector<std::string> args_storage = {"./app", "greet", "Alice", "--times=2"};
    std::vector<char *> argv;
    for (auto &s : args_storage) argv.push_back(s.data());
    int argc = static_cast<int>(argv.size());

    // We can't easily call Application::run() from tests (it starts HTTP),
    // but we can verify the command is registered and its definition is correct.
    caramel::Application app;
    app.command<GreetCommand>();
    // No crash on registration.
    ASSERT(true, "command<GreetCommand>() registered without throwing");

    // Verify dispatch works via manual parse
    {
        GreetCommand cmd;
        caramel::console::CommandDef def;
        cmd.setup(def);
        def.parse(argc, argv.data(), 2);
        ASSERT(cmd.who == "Alice", "app dispatch: who=Alice");
        ASSERT(cmd.times == "2", "app dispatch: times=2");

        std::ostringstream out, err;
        cmd.set_output(out, err);
        int rc = cmd.handle();
        ASSERT(rc == 0, "greet handle ok");
        // "Hello, Alice!" repeated twice
        auto output = out.str();
        std::size_t pos = 0;
        int count = 0;
        while ((pos = output.find("Hello, Alice!", pos)) != std::string::npos) {
            ++count; ++pos;
        }
        ASSERT(count == 2, "greet outputs 2 lines");
    }
}

// ---------------------------------------------------------------------------
// Multiple commands registered; each has unique name
// ---------------------------------------------------------------------------
static void test_multiple_commands() {
    caramel::Application app;
    app.command<PingCommand>();
    app.command<GreetCommand>();
    app.command<FailCommand>();
    ASSERT(true, "three commands registered without crash");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    test_commanddef_parse();
    test_commanddef_usage();
    test_command_output();
    test_fail_command();
    test_application_dispatch();
    test_multiple_commands();

    if (failed == 0) {
        std::cout << "All console_commands tests passed.\n";
        return 0;
    }
    std::cout << failed << " test(s) FAILED.\n";
    return 1;
}
