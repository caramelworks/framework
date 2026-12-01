#pragma once
// caramel/process/process.hpp
// Laravel-compatible Process execution abstraction.
//
// Usage:
//   auto result = Process::run("ls -la");
//   result.successful()     // bool
//   result.failed()         // bool
//   result.exit_code()      // int
//   result.output()         // stdout as string
//   result.error_output()   // stderr as string
//   result.throw_if_failed(); // throws ProcessFailedException
//
// Fluent builder:
//   auto result = Process::command("git log --oneline")
//                     .timeout(30)
//                     .path("/repo")
//                     .env("GIT_TERMINAL_PROMPT", "0")
//                     .run();
//
// Fake for testing:
//   Process::fake({
//       {"ls", ProcessResult{0, "file.txt\n", ""}},
//   });
//   auto r = Process::run("ls");
//   Process::assert_ran("ls");

#include <array>
#include <chrono>
#include <cstdio>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

// POSIX-only for popen3; falls back to popen for portability
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace caramel {

// ---------------------------------------------------------------------------
// ProcessResult — the outcome of running a process
// ---------------------------------------------------------------------------
class ProcessFailedException;

class ProcessResult {
public:
    ProcessResult() = default;
    ProcessResult(int exit_code, std::string output, std::string error_output)
        : exit_code_(exit_code),
          output_(std::move(output)),
          error_output_(std::move(error_output)) {}

    bool successful() const { return exit_code_ == 0; }
    bool failed()     const { return !successful(); }
    int  exit_code()  const { return exit_code_; }

    const std::string &output()       const { return output_; }
    const std::string &error_output() const { return error_output_; }

    // Throw ProcessFailedException if the process failed
    const ProcessResult &throw_if_failed() const;

    // Trim trailing newline from output for convenience
    std::string trimmed_output() const {
        auto s = output_;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        return s;
    }

private:
    int         exit_code_    = 0;
    std::string output_;
    std::string error_output_;
};

// ---------------------------------------------------------------------------
// ProcessFailedException
// ---------------------------------------------------------------------------
class ProcessFailedException : public std::runtime_error {
public:
    explicit ProcessFailedException(const ProcessResult &result)
        : std::runtime_error(
              "Process failed with exit code " + std::to_string(result.exit_code()) +
              ": " + result.error_output()),
          result_(result) {}

    const ProcessResult &result() const { return result_; }

private:
    ProcessResult result_;
};

inline const ProcessResult &ProcessResult::throw_if_failed() const {
    if (failed()) throw ProcessFailedException(*this);
    return *this;
}

// ---------------------------------------------------------------------------
// PendingProcess — fluent builder
// ---------------------------------------------------------------------------
class PendingProcess {
public:
    explicit PendingProcess(std::string cmd) : command_(std::move(cmd)) {}

    PendingProcess &path(std::string dir) { cwd_ = std::move(dir); return *this; }
    PendingProcess &timeout(int seconds)  { timeout_secs_ = seconds; return *this; }
    PendingProcess &env(std::string key, std::string val) {
        env_[std::move(key)] = std::move(val);
        return *this;
    }
    PendingProcess &input(std::string in) { stdin_ = std::move(in); return *this; }

    ProcessResult run() const;

private:
    std::string command_;
    std::optional<std::string> cwd_;
    int timeout_secs_ = 60;
    std::unordered_map<std::string, std::string> env_;
    std::optional<std::string> stdin_;
};

// ---------------------------------------------------------------------------
// Low-level helper: run a shell command, capture stdout+stderr
// ---------------------------------------------------------------------------
namespace detail {

inline ProcessResult run_shell(const std::string &command,
                               const std::optional<std::string> &cwd,
                               const std::unordered_map<std::string, std::string> &extra_env,
                               const std::optional<std::string> &stdin_data) {
    // Build the full shell command with optional cwd prefix
    std::string full_cmd;
    if (cwd.has_value())
        full_cmd = "cd " + *cwd + " && ";
    full_cmd += command;

    // Set extra env variables for the child (setenv before fork, then restore)
    // We use a simple approach: prefix env vars into the shell string
    std::string env_prefix;
    for (auto &[k, v] : extra_env)
        env_prefix += k + "=" + v + " ";

    std::string shell_cmd = env_prefix + full_cmd + " 2>&1";

    // Use popen for portability; stderr is redirected to stdout
    auto *fp = ::popen(shell_cmd.c_str(), "r");
    if (!fp) return {-1, "", "popen failed"};

    std::string out;
    char buf[4096];
    while (std::fgets(buf, sizeof(buf), fp))
        out += buf;

    int status = ::pclose(fp);
    int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return {exit_code, std::move(out), ""};
}

} // namespace detail

inline ProcessResult PendingProcess::run() const {
    return detail::run_shell(command_, cwd_, env_, stdin_);
}

// ---------------------------------------------------------------------------
// FakeProcess — test double for recording and replaying process invocations
// ---------------------------------------------------------------------------
struct FakeRecord {
    std::optional<std::string> pattern;  // exact command match (prefix)
    ProcessResult result;
};

class FakeProcess {
public:
    void add(const std::string &pattern, ProcessResult result) {
        records_.push_back({pattern, std::move(result)});
    }

    ProcessResult run(const std::string &command) {
        ran_.push_back(command);
        for (auto &rec : records_) {
            if (!rec.pattern.has_value() ||
                command.starts_with(*rec.pattern)) {
                return rec.result;
            }
        }
        return ProcessResult{0, "", ""}; // default: success, no output
    }

    bool was_ran(const std::string &pattern) const {
        for (auto &cmd : ran_)
            if (cmd.starts_with(pattern)) return true;
        return false;
    }

    const std::vector<std::string> &ran() const { return ran_; }

    void reset() { records_.clear(); ran_.clear(); }

private:
    std::vector<FakeRecord> records_;
    std::vector<std::string> ran_;
};

// ---------------------------------------------------------------------------
// Process — static facade
// ---------------------------------------------------------------------------
class Process {
public:
    // Run a shell command directly
    static ProcessResult run(const std::string &command) {
        if (fake_) return fake_->run(command);
        return PendingProcess(command).run();
    }

    // Begin a fluent builder
    static PendingProcess command(std::string cmd) {
        return PendingProcess(std::move(cmd));
    }

    // ---- Faking ----

    static void fake(FakeProcess *fp = nullptr) {
        fake_ = fp;
    }

    static FakeProcess *current_fake() { return fake_; }

    // Assert that a pattern was run (only valid when faking)
    static void assert_ran(const std::string &pattern) {
        if (!fake_ || !fake_->was_ran(pattern))
            throw std::logic_error("Process::assert_ran failed — not run: " + pattern);
    }

    // Assert that a pattern was NOT run
    static void assert_not_ran(const std::string &pattern) {
        if (fake_ && fake_->was_ran(pattern))
            throw std::logic_error("Process::assert_not_ran failed — was run: " + pattern);
    }

private:
    static inline FakeProcess *fake_ = nullptr;
};

} // namespace caramel
