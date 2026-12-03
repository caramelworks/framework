#include "serve.hpp"
#include "process.hpp"
#include <algorithm>
#include <caramel/support/terminal.hpp>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace caramel::console {
bool ready(const std::string &host, int port, const std::string &token);
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
volatile std::sig_atomic_t stopping = 0;
void on_signal(int) { stopping = 1; }
struct Signals {
    using Handler = void (*)(int);
    Handler previous_int, previous_term;
    Signals() {
        stopping = 0;
        previous_int = std::signal(SIGINT, on_signal);
        previous_term = std::signal(SIGTERM, on_signal);
    }
    ~Signals() {
        std::signal(SIGINT, previous_int);
        std::signal(SIGTERM, previous_term);
    }
};
struct AppLock {
    int fd;
    explicit AppLock(const fs::path &root) {
        if (!fs::is_regular_file(root / "CMakeLists.txt") || !fs::is_directory(root / "bootstrap"))
            throw std::runtime_error(
                "Run this command inside a Caramel application (or use --app)");
        fs::create_directories(root / ".caramel");
        fd = ::open((root / ".caramel/build.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (fd < 0)
            throw std::runtime_error("Cannot open application build lock");
        if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd);
            throw std::runtime_error(
                "Another caramel command is building or serving this application");
        }
    }
    ~AppLock() { ::close(fd); }
    AppLock(const AppLock &) = delete;
    AppLock &operator=(const AppLock &) = delete;
};
using Snapshot = std::map<fs::path, std::pair<fs::file_time_type, std::uintmax_t>>;
class Watcher {
    fs::path root_;
    std::vector<fs::path> roots_;
    std::vector<fs::path> excluded_;
    bool ignored(const fs::path &path) const {
        const auto relative = path.lexically_relative(root_);
        for (const auto &part : relative) {
            static const std::set<std::string> ignored_names{
                ".git", ".caramel", "build", "storage", "node_modules", "vendor", "_deps"};
            if (ignored_names.contains(part.string()))
                return true;
        }
        for (const auto &exclude : excluded_) {
            const auto rel = relative.lexically_relative(exclude);
            if (rel == "." || (!rel.empty() && *rel.begin() != ".."))
                return true;
        }
        return false;
    }
    static bool is_runtime_artifact(const fs::path &path) {
        const auto ext = path.extension().string();
        static const std::set<std::string> runtime_extensions{
            ".sqlite", ".sqlite-wal", ".sqlite-shm", ".sqlite-journal",
            ".db", ".db-wal", ".db-shm", ".db-journal",
            ".log", ".cache"};
        return runtime_extensions.contains(ext);
    }
    static fs::path validate(const std::string &text) {
        auto path = fs::path(text).lexically_normal();
        if (path.empty() || path.is_absolute())
            throw std::invalid_argument("Watch/exclude paths must be relative to the app");
        for (const auto &part : path)
            if (part == "..")
                throw std::invalid_argument("Watch/exclude paths must stay inside the app");
        return path;
    }

  public:
    explicit Watcher(const ServeOptions &options) : root_(options.root) {
        for (const auto *path :
             {"app", "bootstrap", "routes", "config", "database", "resources", "public", "tests",
              "cmake", "CMakeLists.txt", "CMakePresets.json", ".env"})
            roots_.push_back(root_ / path);
        for (const auto &path : options.watch)
            roots_.push_back(root_ / validate(path));
        for (const auto &path : options.exclude)
            excluded_.push_back(validate(path));
    }
    Snapshot scan() const {
        Snapshot result;
        auto add = [&](const fs::path &path) {
            if (ignored(path) || is_runtime_artifact(path))
                return;
            std::error_code ec;
            auto status = fs::symlink_status(path, ec);
            if (ec || !fs::is_regular_file(status))
                return;
            auto time = fs::last_write_time(path, ec);
            if (ec)
                return;
            auto size = fs::file_size(path, ec);
            if (!ec)
                result[path] = {time, size};
        };
        for (const auto &root : roots_) {
            if (ignored(root))
                continue;
            std::error_code ec;
            const auto status = fs::symlink_status(root, ec);
            if (ec || fs::is_symlink(status))
                continue;
            if (!fs::is_directory(status)) {
                add(root);
                continue;
            }
            for (fs::recursive_directory_iterator
                     it(root, fs::directory_options::skip_permission_denied, ec),
                 end;
                 it != end && !ec; it.increment(ec)) {
                if (ignored(it->path())) {
                    it.disable_recursion_pending();
                    continue;
                }
                add(it->path());
            }
        }
        return result;
    }
};
bool compiled(const fs::path &path) {
    static const std::set<std::string> extensions{".cpp", ".cc",  ".cxx", ".c",   ".h",
                                                  ".hpp", ".hxx", ".hh",  ".inc", ".cmake"};
    return extensions.contains(path.extension().string()) || path.filename() == "CMakeLists.txt" ||
           path.filename() == "CMakePresets.json";
}
bool requires_build(const Snapshot &previous, const Snapshot &current) {
    for (const auto &[path, stamp] : current) {
        const auto old = previous.find(path);
        if (compiled(path) && (old == previous.end() || old->second != stamp))
            return true;
    }
    for (const auto &[path, stamp] : previous)
        if (compiled(path) && !current.contains(path))
            return true;
    return false;
}
int execute(const std::vector<std::string> &args, const fs::path &root) {
    Process child(args, root);
    while (!stopping) {
        if (auto result = child.poll())
            return *result;
        std::this_thread::sleep_for(20ms);
    }
    return 130;
}
bool build(const fs::path &root) {
    std::cout << caramel::term::cyan("[caramel]") << " " << "Building application...\n" << std::flush;
    return execute({"cmake", "-S", root.string(), "-B", (root / "build").string(),
                    "-DCMAKE_BUILD_TYPE=Release"},
                   root) == 0 &&
           execute({"cmake", "--build", (root / "build").string(), "--parallel", "2"}, root) == 0;
}
struct Generations {
    std::set<fs::path> owned;
    std::size_t next = 0;
    ~Generations() {
        for (const auto &path : owned) {
            std::error_code error;
            fs::remove(path, error);
        }
    }
    void discard(const fs::path &path) {
        std::error_code error;
        fs::remove(path, error);
        if (!error)
            owned.erase(path);
    }
    fs::path copy(const fs::path &root) {
        fs::create_directories(root / ".caramel/run");
        auto path = root / ".caramel/run" /
                    ("worker-" + std::to_string(::getpid()) + "-" + std::to_string(next++));
        fs::copy_file(root / "build/caramel-app", path, fs::copy_options::overwrite_existing);
        owned.insert(path);
        return path;
    }
};
} // namespace
int serve(const ServeOptions &options) {
    AppLock lock(options.root);
    Signals signals;
    Watcher watcher(options);
    Generations generations;
    std::unique_ptr<Process> worker;
    fs::path good;
    std::string token;
    unsigned launches = 0;
    int restarts = 0;
    auto launch = [&](const fs::path &binary) {
        token = std::to_string(::getpid()) + "-" + std::to_string(++launches);
        worker = std::make_unique<Process>(
            std::vector<std::string>{binary.string(), "--host", options.host, "--port",
                                     std::to_string(options.port), "--ready-token", token},
            options.root);
        const auto deadline = Clock::now() + 5s;
        const auto probe_host = options.host == "0.0.0.0" ? "127.0.0.1"
                                : options.host == "::"    ? "::1"
                                                          : options.host;
        while (!stopping && Clock::now() < deadline) {
            if (worker->poll())
                return false;
            if (ready(probe_host, options.port, token)) {
                std::cout << caramel::term::cyan("[caramel]") << " " << "Ready "
                          << caramel::term::green("http://" + options.host + ":" + std::to_string(options.port))
                          << " pid=" << worker->pid() << '\n'
                          << std::flush;
                return true;
            }
            std::this_thread::sleep_for(20ms);
        }
        return false;
    };
    auto observed = watcher.scan();
    Snapshot applied;
    auto changed_at = Clock::now() - std::chrono::milliseconds(options.debounce_ms);
    bool pending = true;
    bool initial = true;
    std::cout << caramel::term::cyan("[caramel]") << " "
              << (options.no_watch ? "Watch disabled" : "Watching application; Ctrl+C to stop")
              << '\n'
              << std::flush;
    while (!stopping) {
        auto now = Clock::now();
        if (!options.no_watch) {
            auto current = watcher.scan();
            if (current != observed) {
                observed = std::move(current);
                pending = true;
                changed_at = now;
                restarts = 0;
                std::cout << caramel::term::cyan("[caramel]") << " " << "Change detected\n" << std::flush;
            }
        }
        if (pending && now - changed_at >= std::chrono::milliseconds(options.debounce_ms)) {
            pending = false;
            const auto started = Clock::now();
            const auto building = observed;
            const bool needs_build = initial || good.empty() || requires_build(applied, building);
            initial = false;
            if (needs_build && !build(options.root)) {
                if (stopping)
                    break;
                std::cout
                    << caramel::term::cyan("[caramel]") << " " << "Build failed; last working server retained. Edit to retry.\n"
                    << std::flush;
                if (options.no_watch)
                    return 1;
                continue;
            }
            if (stopping)
                break;
            if (!options.no_watch && watcher.scan() != building) {
                std::cout << caramel::term::cyan("[caramel]") << " " << "Changes during build; queuing latest sources\n"
                          << std::flush;
                pending = true;
                continue;
            }
            const auto candidate = needs_build ? generations.copy(options.root) : good;
            if (!needs_build)
                std::cout << caramel::term::cyan("[caramel]") << " " << "Runtime assets changed; restarting without compilation\n"
                          << std::flush;
            worker.reset();
            bool success = false;
            try {
                success = launch(candidate);
            } catch (const std::exception &error) {
                std::cerr << error.what() << '\n';
            }
            if (success) {
                if (!good.empty() && candidate != good)
                    generations.discard(good);
                good = candidate;
                applied = building;
                restarts = 0;
                std::cout << caramel::term::cyan("[caramel]") << " " << "Reload complete in "
                          << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() -
                                                                                   started)
                                 .count()
                          << " ms\n"
                          << std::flush;
            } else {
                worker.reset();
                if (candidate != good)
                    generations.discard(candidate);
                std::cerr
                    << caramel::term::cyan("[caramel]") << " " << "Worker failed readiness; restoring last working generation\n";
                if (!good.empty() && !stopping)
                    launch(good);
                if (options.no_watch)
                    return 1;
            }
        }
        if (worker && worker->poll()) {
            worker.reset();
            if (options.no_watch)
                return 1;
            if (!good.empty() && restarts < 3) {
                ++restarts;
                std::cout << caramel::term::cyan("[caramel]") << " " << "Worker exited; restart " << restarts << "/3\n"
                          << std::flush;
                std::this_thread::sleep_for(100ms * restarts);
                if (!stopping)
                    launch(good);
            } else {
                std::cerr << caramel::term::cyan("[caramel]") << " " << "Restart limit reached; edit to retry\n";
            }
        }
        std::this_thread::sleep_for(50ms);
    }
    std::cout << caramel::term::cyan("[caramel]") << " " << "Stopping\n" << std::flush;
    return 0;
}
int app_command(const fs::path &root, const std::string &command) {
    AppLock lock(root);
    Signals signals;
    if (!build(root))
        return 1;
    return execute({(root / "build/caramel-app").string(), command}, root);
}

int app_interactive(const fs::path &root, const std::string &command) {
    AppLock lock(root);
    Signals signals;
    if (!build(root))
        return 1;
    // Replace this process with the app binary so stdin is fully inherited.
    auto binary = (root / "build/caramel-app").string();
    ::execlp(binary.c_str(), binary.c_str(), command.c_str(), nullptr);
    // execlp only returns on failure.
    std::cerr << caramel::term::cyan("[caramel]") << " " << "Cannot exec " << binary << '\n';
    return 1;
}

int run_tests(const fs::path &root, const std::string &filter) {
    AppLock lock(root);
    Signals signals;
    std::cout << caramel::term::cyan("[caramel]") << " " << "Building application with tests...\n" << std::flush;
    const auto build_dir = (root / "build").string();
    if (execute({"cmake", "-S", root.string(), "-B", build_dir,
                 "-DCMAKE_BUILD_TYPE=Debug", "-DBUILD_TESTING=ON"}, root) != 0)
        return 1;
    if (execute({"cmake", "--build", build_dir, "--parallel", "2"}, root) != 0)
        return 1;
    std::cout << caramel::term::cyan("[caramel]") << " " << "Running tests...\n" << std::flush;
    std::vector<std::string> ctest_args = {"ctest", "--test-dir", build_dir,
                                           "--output-on-failure"};
    if (!filter.empty()) {
        ctest_args.push_back("-R");
        ctest_args.push_back(filter);
    }
    return execute(ctest_args, root);
}
} // namespace caramel::console
