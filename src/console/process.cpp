#include "process.hpp"
#include <csignal>
#include <stdexcept>
#include <thread>
#include <unistd.h>

namespace caramel::console {
using namespace std::chrono_literals;
Process::Process(const std::vector<std::string> &arguments, const std::filesystem::path &cwd) {
    if (arguments.empty())
        throw std::invalid_argument("Empty process command");
    const int init = uv_loop_init(&loop_);
    if (init != 0)
        throw std::runtime_error(uv_strerror(init));
    std::vector<char *> argv;
    for (const auto &arg : arguments)
        argv.push_back(const_cast<char *>(arg.c_str()));
    argv.push_back(nullptr);
    uv_stdio_container_t stdio[3]{};
    for (int i = 0; i < 3; ++i) {
        stdio[i].flags = i == 0 ? UV_IGNORE : UV_INHERIT_FD;
        stdio[i].data.fd = i;
    }
    const auto directory = cwd.string();
    uv_process_options_t options{};
    options.file = argv[0];
    options.args = argv.data();
    options.cwd = directory.c_str();
    options.flags = UV_PROCESS_DETACHED;
    options.stdio_count = 3;
    options.stdio = stdio;
    options.exit_cb = [](uv_process_t *handle, int64_t status, int signal) {
        auto *self = static_cast<Process *>(handle->data);
        // Detached groups belong exclusively to this child. Reap any surviving descendants.
        ::kill(-handle->pid, SIGKILL);
        self->result_ = signal ? 128 + signal : static_cast<int>(status);
        uv_close(reinterpret_cast<uv_handle_t *>(handle),
                 [](uv_handle_t *closed) { static_cast<Process *>(closed->data)->closed_ = true; });
    };
    process_.data = this;
    const int error = uv_spawn(&loop_, &process_, &options);
    if (error != 0) {
        uv_close(reinterpret_cast<uv_handle_t *>(&process_), nullptr);
        uv_run(&loop_, UV_RUN_DEFAULT);
        uv_loop_close(&loop_);
        throw std::runtime_error("Cannot start " + arguments[0] + ": " + uv_strerror(error));
    }
}
Process::~Process() {
    stop();
    uv_loop_close(&loop_);
}
std::optional<int> Process::poll() {
    uv_run(&loop_, UV_RUN_NOWAIT);
    return result_;
}
void Process::stop() {
    if (closed_)
        return;
    if (!poll()) {
        ::kill(-process_.pid, SIGTERM);
        auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!poll() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(10ms);
        // Includes compiler/linker descendants even if the group leader has exited.
        ::kill(-process_.pid, SIGKILL);
    }
    while (!closed_) {
        uv_run(&loop_, UV_RUN_NOWAIT);
        if (!closed_)
            std::this_thread::sleep_for(10ms);
    }
}
} // namespace caramel::console
