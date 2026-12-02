#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace caramel::console {
struct ServeOptions {
    std::filesystem::path root;
    std::string host = "127.0.0.1";
    int port = 8000;
    bool no_watch = false;
    int debounce_ms = 150;
    std::vector<std::string> watch;
    std::vector<std::string> exclude;
};
int serve(const ServeOptions &options);
int app_command(const std::filesystem::path &root, const std::string &command);
int app_interactive(const std::filesystem::path &root, const std::string &command);
int run_tests(const std::filesystem::path &root, const std::string &filter);
} // namespace caramel::console
