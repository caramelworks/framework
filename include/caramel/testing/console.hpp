// include/caramel/testing/console.hpp
// Console testing helpers — isolated command execution with output capture
// and assertion helpers. Inspired by Laravel's PendingCommand / Artisan testing.
//
// Usage:
//   struct MyCommand : caramel::console::Command {
//       std::string name() const override { return "greet"; }
//       std::string description() const override { return "Say hello"; }
//       int handle() override { line("Hello, World!"); return 0; }
//   };
//
//   CommandTester tester;
//   auto result = tester.run<MyCommand>();
//   result.assert_exit_code(0);
//   result.assert_output_contains("Hello");
//   result.assert_output_missing("Error");
//
//   // With arguments/options:
//   auto result2 = tester.call("greet", {"--name", "Alice"});
//   result2.assert_ok();
#pragma once
#include <caramel/console/command.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::testing {

// ---------------------------------------------------------------------------
// CommandResult — holds captured output and exit code with assertion helpers
// ---------------------------------------------------------------------------
class CommandResult {
public:
    CommandResult(int exit_code, std::string out, std::string err)
        : exit_code_(exit_code), output_(std::move(out)), error_output_(std::move(err)) {}

    // ---- accessors ----
    int         exit_code()    const { return exit_code_; }
    std::string output()       const { return output_; }
    std::string error_output() const { return error_output_; }

    bool ok()   const { return exit_code_ == 0; }

    // ---- assertions ----
    const CommandResult &assert_exit_code(int expected) const {
        if (exit_code_ != expected)
            throw std::logic_error("CommandResult: expected exit code " +
                                   std::to_string(expected) + " but got " +
                                   std::to_string(exit_code_) +
                                   "\nOutput: " + output_ +
                                   "\nError: " + error_output_);
        return *this;
    }

    const CommandResult &assert_ok() const {
        return assert_exit_code(0);
    }

    const CommandResult &assert_failed() const {
        if (exit_code_ == 0)
            throw std::logic_error("CommandResult: expected non-zero exit code");
        return *this;
    }

    const CommandResult &assert_output_contains(const std::string &substr) const {
        if (output_.find(substr) == std::string::npos &&
            error_output_.find(substr) == std::string::npos)
            throw std::logic_error("CommandResult: output does not contain '" +
                                   substr + "'\nOutput: " + output_ +
                                   "\nError: " + error_output_);
        return *this;
    }

    const CommandResult &assert_output_missing(const std::string &substr) const {
        if (output_.find(substr) != std::string::npos ||
            error_output_.find(substr) != std::string::npos)
            throw std::logic_error("CommandResult: output unexpectedly contains '" +
                                   substr + "'");
        return *this;
    }

    const CommandResult &assert_stdout_contains(const std::string &substr) const {
        if (output_.find(substr) == std::string::npos)
            throw std::logic_error("CommandResult: stdout does not contain '" +
                                   substr + "'\nStdout: " + output_);
        return *this;
    }

    const CommandResult &assert_stderr_contains(const std::string &substr) const {
        if (error_output_.find(substr) == std::string::npos)
            throw std::logic_error("CommandResult: stderr does not contain '" +
                                   substr + "'\nStderr: " + error_output_);
        return *this;
    }

    // Fluent output for debugging
    const CommandResult &dump() const {
        std::cout << "=== stdout ===\n" << output_ << "\n";
        std::cout << "=== stderr ===\n" << error_output_ << "\n";
        std::cout << "=== exit code: " << exit_code_ << " ===\n";
        return *this;
    }

private:
    int         exit_code_;
    std::string output_;
    std::string error_output_;
};

// ---------------------------------------------------------------------------
// CommandTester — isolated command runner
// ---------------------------------------------------------------------------
class CommandTester {
public:
    // Run a command type with optional argv-style arguments
    // Template instantiates the Command and runs it in isolation
    template<typename Cmd, typename... Args>
    CommandResult run(Args &&...args) {
        static_assert(std::is_base_of_v<caramel::console::Command, Cmd>,
                      "Cmd must derive from caramel::console::Command");
        Cmd cmd(std::forward<Args>(args)...);
        return execute(cmd);
    }

    // Run a command instance (for commands needing constructor arguments)
    CommandResult call(caramel::console::Command &cmd) {
        return execute(cmd);
    }

    // Supply stdin for interactive commands
    CommandTester &with_stdin(const std::string &input) {
        stdin_data_ = input;
        return *this;
    }

    // Run a command with fake argv (simulates command-line parsing)
    // argv_args: list of argument strings after the command name
    template<typename Cmd>
    CommandResult run_with_args(std::vector<std::string> argv_args) {
        Cmd cmd;
        return execute_with_args(cmd, std::move(argv_args));
    }

private:
    std::optional<std::string> stdin_data_;

    CommandResult execute(caramel::console::Command &cmd) {
        std::ostringstream out_stream, err_stream;
        std::istringstream in_stream(stdin_data_.value_or(""));

        cmd.set_output(out_stream, err_stream);
        cmd.set_input(in_stream);

        int code = 0;
        try {
            code = cmd.handle();
        } catch (const std::exception &e) {
            err_stream << "Exception: " << e.what() << "\n";
            code = 1;
        } catch (...) {
            err_stream << "Unknown exception\n";
            code = 1;
        }

        stdin_data_.reset();
        return CommandResult{code, out_stream.str(), err_stream.str()};
    }

    CommandResult execute_with_args(caramel::console::Command &cmd,
                                    std::vector<std::string> argv_args) {
        // Build a fake argv: argv[0]=program, argv[1]=command, rest=args
        std::vector<std::string> all_args = {"caramel", cmd.name()};
        for (auto &a : argv_args) all_args.push_back(a);

        std::vector<char *> argv_ptrs;
        argv_ptrs.reserve(all_args.size());
        for (auto &s : all_args) argv_ptrs.push_back(s.data());

        int argc = static_cast<int>(argv_ptrs.size());

        caramel::console::CommandDef def;
        cmd.setup(def);
        try {
            def.parse(argc, argv_ptrs.data(), 2);
        } catch (const std::exception &e) {
            return CommandResult{1, "", std::string("Parse error: ") + e.what() + "\n"};
        }

        return execute(cmd);
    }
};

// ---------------------------------------------------------------------------
// PendingCommand — fluent command builder (Laravel-style)
// ---------------------------------------------------------------------------
template<typename Cmd>
class PendingCommand {
public:
    explicit PendingCommand(CommandTester &tester) : tester_(tester) {}

    PendingCommand &with_argument(const std::string &arg) {
        args_.push_back(arg);
        return *this;
    }

    PendingCommand &with_option(const std::string &opt, const std::string &value) {
        args_.push_back(opt);
        args_.push_back(value);
        return *this;
    }

    PendingCommand &with_flag(const std::string &flag) {
        args_.push_back(flag);
        return *this;
    }

    PendingCommand &with_input(const std::string &input) {
        tester_.with_stdin(input);
        return *this;
    }

    CommandResult run() {
        return tester_.run_with_args<Cmd>(std::move(args_));
    }

private:
    CommandTester           &tester_;
    std::vector<std::string> args_;
};

} // namespace caramel::testing
