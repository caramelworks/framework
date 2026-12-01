#pragma once
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <uv.h>
#include <vector>

namespace caramel::console {
// Single-owner libuv child. Each detached POSIX group contains its build descendants.
class Process {
  public:
    Process(const std::vector<std::string> &arguments, const std::filesystem::path &cwd);
    ~Process();
    Process(const Process &) = delete;
    Process &operator=(const Process &) = delete;
    std::optional<int> poll();
    void stop();
    int pid() const { return process_.pid; }

  private:
    uv_loop_t loop_{};
    uv_process_t process_{};
    std::optional<int> result_;
    bool closed_ = false;
};
} // namespace caramel::console
