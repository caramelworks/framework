#include "generate.hpp"
#include "serve.hpp"
#include <CLI/CLI.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <uv.h>

namespace fs = std::filesystem;
namespace {
fs::path executable_prefix() {
    char buffer[8192];
    size_t size = sizeof(buffer);
    if (uv_exepath(buffer, &size) != 0)
        throw std::runtime_error("Cannot locate caramel executable");
    return fs::path(std::string(buffer, size)).parent_path().parent_path();
}
void create_app(const fs::path &destination) {
    if (fs::exists(destination))
        throw std::runtime_error("Destination already exists: " + destination.string());
    const auto prefix = executable_prefix();
    auto skeleton = prefix / "share/caramel/skeleton";
    auto package = prefix / "lib/cmake/Caramel";
    if (!fs::exists(skeleton))
        skeleton = CARAMEL_SOURCE_SKELETON;
    if (!fs::exists(package / "CaramelConfig.cmake"))
        package = CARAMEL_BUILD_PACKAGE_DIR;
    fs::create_directories(destination.parent_path());
    if (!fs::create_directory(destination))
        throw std::runtime_error("Cannot create destination");
    try {
        fs::copy(skeleton, destination, fs::copy_options::recursive);
        const auto cmake = destination / "CMakeLists.txt";
        std::ifstream input(cmake);
        std::string contents{std::istreambuf_iterator<char>(input), {}};
        const std::string marker = "@CARAMEL_PACKAGE_DIR@";
        auto pos = contents.find(marker);
        if (pos == std::string::npos)
            throw std::runtime_error("Invalid application skeleton");
        // Bracket arguments prevent CMake interpreting spaces, dollars or semicolons in paths.
        const auto value = package.generic_string();
        if (value.find("]=]") != std::string::npos)
            throw std::runtime_error("Unsupported framework path");
        contents.replace(pos - 1, marker.size() + 2, "[=[" + value + "]=]");
        std::ofstream output(cmake);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output << contents;
    } catch (...) {
        fs::remove_all(destination); // Only the directory created exclusively above.
        throw;
    }
    std::cout << "Application created at " << destination.string() << '\n';
}
} // namespace
int main(int argc, char **argv) {
    CLI::App cli{"Caramel — independent native C++ web framework"};
    cli.set_version_flag("--version", "Caramel 0.1.0");
    cli.require_subcommand(1);
    std::string destination;
    auto *create = cli.add_subcommand("new", "Create an application");
    create->add_option("path", destination)->required();
    caramel::console::ServeOptions options;
    std::string app_path = ".";
    cli.add_option("--app", app_path, "Application directory");
    auto *serve = cli.add_subcommand("serve", "Build and serve with automatic reload");
    serve->add_option("--host", options.host)->default_val("127.0.0.1");
    serve->add_option("--port", options.port)->check(CLI::Range(1, 65535))->default_val(8000);
    serve->add_flag("--no-watch", options.no_watch, "Build once; disable watching");
    serve->add_option("--debounce", options.debounce_ms, "Settle time in milliseconds")
        ->check(CLI::Range(20, 5000));
    serve->add_option("--watch", options.watch, "Additional relative watch root (repeatable)");
    serve->add_option("--exclude", options.exclude, "Relative subtree to ignore (repeatable)");
    std::string provider_name;
    auto *provider =
        cli.add_subcommand("make-provider", "Create a service provider")->alias("make:provider");
    provider->add_option("name", provider_name)->required();
    std::string command_name;
    auto *make_cmd =
        cli.add_subcommand("make-command", "Create a console command")->alias("make:command");
    make_cmd->add_option("name", command_name)->required();
    std::string controller_name;
    auto *make_ctrl =
        cli.add_subcommand("make-controller", "Create an HTTP controller")->alias("make:controller");
    make_ctrl->add_option("name", controller_name)->required();
    std::string model_name;
    bool model_migration = false;
    auto *make_model_cmd =
        cli.add_subcommand("make-model", "Create an Eloquent model")->alias("make:model");
    make_model_cmd->add_option("name", model_name)->required();
    make_model_cmd->add_flag("-m,--migration", model_migration, "Also generate a migration file");
    std::string middleware_name;
    auto *make_mw =
        cli.add_subcommand("make-middleware", "Create a middleware")->alias("make:middleware");
    make_mw->add_option("name", middleware_name)->required();
    std::string test_name;
    auto *make_test_cmd =
        cli.add_subcommand("make-test", "Create a test file stub")->alias("make:test");
    make_test_cmd->add_option("name", test_name)->required();
    std::string test_filter;
    auto *test_cmd = cli.add_subcommand("test", "Build and run application tests");
    test_cmd->add_option("-f,--filter", test_filter, "CTest regex filter")->default_val("");
    auto *routes =
        cli.add_subcommand("route-list", "Build and list application routes")->alias("route:list");
    auto *migrate_cmd =
        cli.add_subcommand("migrate", "Run pending database migrations");
    auto *rollback_cmd =
        cli.add_subcommand("migrate-rollback", "Roll back the last migration batch")->alias("migrate:rollback");
    std::string down_message = "Be right back.";
    int down_retry = 0;
    int down_refresh = 0;
    auto *down_cmd = cli.add_subcommand("down", "Put the application into maintenance mode");
    down_cmd->add_option("--message", down_message, "Maintenance message")->default_val("Be right back.");
    down_cmd->add_option("--retry", down_retry, "Retry-After seconds")->default_val(0);
    down_cmd->add_option("--refresh", down_refresh, "Refresh seconds")->default_val(0);
    auto *up_cmd = cli.add_subcommand("up", "Bring the application out of maintenance mode");
    try {
        cli.parse(argc, argv);
        if (*create)
            create_app(fs::absolute(destination));
        options.root = fs::absolute(app_path).lexically_normal();
        if (*provider)
            caramel::console::make_provider(options.root, provider_name);
        if (*make_cmd)
            caramel::console::make_command(options.root, command_name);
        if (*make_ctrl)
            caramel::console::make_controller(options.root, controller_name);
        if (*make_model_cmd)
            caramel::console::make_model(options.root, model_name, model_migration);
        if (*make_mw)
            caramel::console::make_middleware(options.root, middleware_name);
        if (*make_test_cmd)
            caramel::console::make_test(options.root, test_name);
        if (*test_cmd)
            return caramel::console::run_tests(options.root, test_filter);
        if (*serve)
            return caramel::console::serve(options);
        if (*routes)
            return caramel::console::app_command(options.root, "route:list");
        if (*migrate_cmd)
            return caramel::console::app_command(options.root, "migrate");
        if (*rollback_cmd)
            return caramel::console::app_command(options.root, "migrate:rollback");
        if (*down_cmd) {
            const auto down_path = options.root / "storage" / "framework" / "down";
            fs::create_directories(down_path.parent_path());
            int64_t ts = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            {
                std::ofstream f(down_path);
                f.exceptions(std::ios::badbit | std::ios::failbit);
                auto esc = [](const std::string& s) {
                    std::string o;
                    for (unsigned char c : s) {
                        if (c == '"') o += "\\\"";
                        else if (c == '\\') o += "\\\\";
                        else o += static_cast<char>(c);
                    }
                    return o;
                };
                f << "{\"message\":\"" << esc(down_message) << "\","
                  << "\"retry\":" << down_retry << ","
                  << "\"refresh\":" << down_refresh << ","
                  << "\"time\":" << ts << "}";
            }
            std::cout << "Application is now in maintenance mode.\n";
            return 0;
        }
        if (*up_cmd) {
            const auto down_path = options.root / "storage" / "framework" / "down";
            if (fs::exists(down_path)) {
                fs::remove(down_path);
                std::cout << "Application is now live.\n";
            } else {
                std::cout << "Application is already live.\n";
            }
            return 0;
        }
        return 0;
    } catch (const CLI::ParseError &error) {
        return cli.exit(error);
    } catch (const std::exception &error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
