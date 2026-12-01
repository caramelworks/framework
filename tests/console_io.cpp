// Unit tests for caramel::console::Command interactive IO, table and ProgressBar.
#include <caramel/console/command.hpp>
#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

static int failed = 0;
#define ASSERT(cond, msg)                                                                   \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "FAIL [" << __LINE__ << "]: " << (msg) << '\n';                   \
            ++failed;                                                                        \
        }                                                                                    \
    } while (false)

// ---------------------------------------------------------------------------
// Minimal command for testing IO helpers
// ---------------------------------------------------------------------------
struct IoCommand : caramel::console::Command {
    std::string name() const override { return "io-test"; }
    std::string description() const override { return "IO test helper"; }
    int handle() override { return 0; }

    // Expose protected helpers as public forwarders
    using Command::ask;
    using Command::confirm;
    using Command::choice;
    using Command::choice_index;
    using Command::table;
    using Command::create_progress;
    using Command::set_output;
    using Command::set_input;
};

// ---------------------------------------------------------------------------
// ask() tests
// ---------------------------------------------------------------------------
static void test_ask() {
    // Normal input
    {
        IoCommand cmd;
        std::istringstream in("Alice\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        auto result = cmd.ask("Your name?");
        ASSERT(result == "Alice", "ask() returns entered text");
    }

    // Empty input → returns default
    {
        IoCommand cmd;
        std::istringstream in("\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        auto result = cmd.ask("Name?", "Bob");
        ASSERT(result == "Bob", "ask() returns default on empty input");
    }

    // No default, empty input → returns ""
    {
        IoCommand cmd;
        std::istringstream in("\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        auto result = cmd.ask("Name?");
        ASSERT(result.empty(), "ask() returns empty string when no default and input empty");
    }

    // EOF input → returns default
    {
        IoCommand cmd;
        std::istringstream in(""); // immediate EOF
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        auto result = cmd.ask("Name?", "Default");
        ASSERT(result == "Default", "ask() returns default on EOF");
    }

    // Prompt contains question text
    {
        IoCommand cmd;
        std::istringstream in("x\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        cmd.ask("What is your quest?", "Grail");
        ASSERT(out.str().find("What is your quest?") != std::string::npos,
               "ask() prints question");
        ASSERT(out.str().find("Grail") != std::string::npos,
               "ask() shows default in prompt");
    }
}

// ---------------------------------------------------------------------------
// confirm() tests
// ---------------------------------------------------------------------------
static void test_confirm() {
    auto make_confirm = [](const std::string &input, bool def) {
        IoCommand cmd;
        std::istringstream in(input);
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        return cmd.confirm("Continue?", def);
    };

    ASSERT(make_confirm("y\n", false) == true,  "confirm 'y' → true");
    ASSERT(make_confirm("Y\n", false) == true,  "confirm 'Y' → true");
    ASSERT(make_confirm("yes\n", false) == true, "confirm 'yes' → true");
    ASSERT(make_confirm("n\n", true)  == false, "confirm 'n' → false");
    ASSERT(make_confirm("N\n", true)  == false, "confirm 'N' → false");
    ASSERT(make_confirm("no\n", true) == false, "confirm 'no' → false");
    ASSERT(make_confirm("\n", true)   == true,  "confirm empty → default true");
    ASSERT(make_confirm("\n", false)  == false, "confirm empty → default false");
    ASSERT(make_confirm("", true)     == true,  "confirm EOF → default true");

    // Prompt shows Y/n hint when default is true
    {
        IoCommand cmd;
        std::istringstream in("\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        cmd.confirm("Sure?", true);
        ASSERT(out.str().find("Y/n") != std::string::npos, "confirm shows Y/n hint");
    }
    // Prompt shows y/N hint when default is false
    {
        IoCommand cmd;
        std::istringstream in("\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        cmd.confirm("Sure?", false);
        ASSERT(out.str().find("y/N") != std::string::npos, "confirm shows y/N hint");
    }
}

// ---------------------------------------------------------------------------
// choice() / choice_index() tests
// ---------------------------------------------------------------------------
static void test_choice() {
    std::vector<std::string> opts = {"red", "green", "blue"};

    // Numeric selection
    {
        IoCommand cmd;
        std::istringstream in("1\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        int idx = cmd.choice_index("Pick color", opts, 0);
        ASSERT(idx == 1, "choice_index numeric '1' → 1");
    }

    // String selection by exact name
    {
        IoCommand cmd;
        std::istringstream in("blue\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        int idx = cmd.choice_index("Pick color", opts, 0);
        ASSERT(idx == 2, "choice_index string 'blue' → 2");
    }

    // Empty input → default
    {
        IoCommand cmd;
        std::istringstream in("\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        int idx = cmd.choice_index("Pick color", opts, 2);
        ASSERT(idx == 2, "choice_index empty → default index 2");
    }

    // choice() returns string value
    {
        IoCommand cmd;
        std::istringstream in("2\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        std::string val = cmd.choice("Pick color", opts, 0);
        ASSERT(val == "blue", "choice() returns string value 'blue'");
    }

    // Out-of-range numeric falls back to default after 3 retries
    {
        IoCommand cmd;
        // 3 invalid inputs then EOF
        std::istringstream in("99\n99\n99\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        int idx = cmd.choice_index("Pick color", opts, 1);
        ASSERT(idx == 1, "choice_index invalid input falls back to default");
    }

    // Prompt contains choices
    {
        IoCommand cmd;
        std::istringstream in("\n");
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(in);
        cmd.choice("Pick color", opts, 0);
        ASSERT(out.str().find("red") != std::string::npos,   "choice prompt shows 'red'");
        ASSERT(out.str().find("green") != std::string::npos, "choice prompt shows 'green'");
        ASSERT(out.str().find("blue") != std::string::npos,  "choice prompt shows 'blue'");
    }
}

// ---------------------------------------------------------------------------
// table() tests
// ---------------------------------------------------------------------------
static void test_table() {
    IoCommand cmd;
    std::ostringstream out, err;
    cmd.set_output(out, err);
    cmd.set_input(std::cin);

    std::vector<std::string> headers = {"ID", "Name", "Role"};
    std::vector<std::vector<std::string>> rows = {
        {"1", "Alice", "admin"},
        {"2", "Bob",   "user"},
    };
    cmd.table(headers, rows);

    auto s = out.str();
    ASSERT(s.find("ID")    != std::string::npos, "table contains header 'ID'");
    ASSERT(s.find("Name")  != std::string::npos, "table contains header 'Name'");
    ASSERT(s.find("Role")  != std::string::npos, "table contains header 'Role'");
    ASSERT(s.find("Alice") != std::string::npos, "table contains row 'Alice'");
    ASSERT(s.find("Bob")   != std::string::npos, "table contains row 'Bob'");
    ASSERT(s.find("admin") != std::string::npos, "table contains row 'admin'");
    ASSERT(s.find('+')     != std::string::npos, "table uses '+' separator");
    ASSERT(s.find('|')     != std::string::npos, "table uses '|' column divider");
    ASSERT(s.find('-')     != std::string::npos, "table uses '-' separator");

    // Verify separators appear at least 3 times (top, middle, bottom)
    int plus_count = 0;
    for (char c : s)
        if (c == '+') ++plus_count;
    // 3 separator lines × (n_cols+1) '+' each = 3 × 4 = 12 for 3 columns
    ASSERT(plus_count >= 3, "table has at least 3 separator sections");
}

// ---------------------------------------------------------------------------
// ProgressBar tests
// ---------------------------------------------------------------------------
static void test_progress_bar() {
    // Initial state
    {
        std::ostringstream out;
        caramel::console::ProgressBar pb(10, out);
        ASSERT(pb.current() == 0, "ProgressBar initial current=0");
        ASSERT(pb.total()   == 10, "ProgressBar total=10");
        ASSERT(!out.str().empty(), "ProgressBar renders on construction");
    }

    // advance()
    {
        std::ostringstream out;
        caramel::console::ProgressBar pb(100, out);
        pb.advance(25);
        ASSERT(pb.current() == 25, "advance(25) → current=25");
        pb.advance(25);
        ASSERT(pb.current() == 50, "advance(25) again → current=50");
    }

    // advance() doesn't exceed total
    {
        std::ostringstream out;
        caramel::console::ProgressBar pb(5, out);
        pb.advance(10);
        ASSERT(pb.current() == 5, "advance beyond total clamps to total");
    }

    // finish()
    {
        std::ostringstream out;
        caramel::console::ProgressBar pb(20, out);
        pb.finish();
        ASSERT(pb.current() == 20, "finish() sets current=total");
        // Output should end with '\n'
        ASSERT(out.str().back() == '\n', "finish() appends newline");
    }

    // create_progress() on Command
    {
        IoCommand cmd;
        std::ostringstream out, err;
        cmd.set_output(out, err);
        cmd.set_input(std::cin);
        auto pb = cmd.create_progress(50);
        ASSERT(pb.total() == 50, "create_progress() total=50");
        pb.advance(10);
        ASSERT(pb.current() == 10, "create_progress() advance works");
    }

    // Output contains fraction string
    {
        std::ostringstream out;
        caramel::console::ProgressBar pb(10, out);
        pb.advance(5);
        auto s = out.str();
        ASSERT(s.find("5/10") != std::string::npos, "progress output contains '5/10'");
    }

    // zero total
    {
        std::ostringstream out;
        caramel::console::ProgressBar pb(0, out);
        pb.finish();
        ASSERT(pb.current() == 0, "zero-total ProgressBar: current stays 0");
    }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    test_ask();
    test_confirm();
    test_choice();
    test_table();
    test_progress_bar();

    if (failed == 0) {
        std::cout << "All console_io tests passed.\n";
        return 0;
    }
    std::cout << failed << " test(s) FAILED.\n";
    return 1;
}
