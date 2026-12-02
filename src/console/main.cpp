#include "generate.hpp"
#include "serve.hpp"
#include <CLI/CLI.hpp>
#include <caramel/config.hpp>
#include <caramel/support/terminal.hpp>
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
    std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Application created successfully.\n\n"
              << "  " << caramel::term::green("Created") << "  " << destination.string() << "\n\n"
              << caramel::term::dim("  cd " + destination.string() + " && caramel serve") << '\n';
}

// Scan app_root/config/ for *.json files, merge into Config, write bootstrap/cache/config.json.
void run_config_cache(const fs::path &root) {
    const auto config_dir = root / "config";
    if (!fs::is_directory(config_dir))
        throw std::runtime_error("config/ directory not found in " + root.string());
    caramel::Config cfg;
    int loaded = 0;
    for (const auto &entry : fs::directory_iterator(config_dir)) {
        if (!entry.is_regular_file()) continue;
        const auto &p = entry.path();
        if (p.extension() != ".json") continue;
        std::ifstream f(p);
        const std::string text{std::istreambuf_iterator<char>(f), {}};
        // Use the stem (e.g. "database" for database.json) as prefix.
        cfg.load_json(text, p.stem().string());
        ++loaded;
    }
    const auto cache_dir = root / "bootstrap" / "cache";
    fs::create_directories(cache_dir);
    cfg.save_cache(cache_dir / "config.json");
    std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Configuration cached from " << loaded << " file(s).\n";
}

void run_config_clear(const fs::path &root) {
    const auto cache_file = root / "bootstrap" / "cache" / "config.json";
    std::error_code ec;
    if (fs::remove(cache_file, ec))
        std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Configuration cache cleared.\n";
    else
        std::cout << '\n' << caramel::term::bg_yellow("  WARN  ") << " No configuration cache to clear.\n";
}
} // namespace
namespace {
void print_help(const CLI::App & /*cli*/) {
    namespace term = caramel::term;
    std::cout << '\n' << "  " << term::bold(term::green("Caramel Framework")) << " " << term::dim("0.1.0") << "\n\n";
    std::cout << "  " << term::yellow("Usage:") << "\n";
    std::cout << "    caramel [options] <command> [arguments]\n\n";
    std::cout << "  " << term::yellow("Options:") << "\n";
    std::cout << "    " << term::green("--help") << "         Show this help message\n";
    std::cout << "    " << term::green("--version") << "      Display version\n";
    std::cout << "    " << term::green("--app") << " <path>   Application directory\n\n";
    // Group subcommands by category
    struct CmdInfo { std::string name; std::string desc; };
    std::vector<std::pair<std::string, std::vector<CmdInfo>>> groups = {
        {"Available commands", {{"new", "Create an application"}, {"serve", "Build and serve with automatic reload"}, {"tinker", "Interactive application shell"}}},
        {"make", {{"make:provider", "Create a service provider"}, {"make:command", "Create a console command"},
                  {"make:controller", "Create an HTTP controller"}, {"make:model", "Create an Eloquent model"},
                  {"make:middleware", "Create a middleware"}, {"make:test", "Create a test file stub"},
                  {"make:job", "Create a queued job"}, {"make:migration", "Create a database migration"},
                  {"make:policy", "Create an authorization policy"}, {"make:seeder", "Create a database seeder"}}},
        {"db", {{"migrate", "Run pending database migrations"}, {"migrate:rollback", "Roll back the last migration batch"},
                {"db:seed", "Seed the database with records"}}},
        {"config", {{"config:cache", "Serialize configuration"}, {"config:clear", "Remove the configuration cache"},
                    {"optimize", "Cache configuration and framework resources"}, {"optimize:clear", "Remove all optimization caches"}}},
        {"route", {{"route:list", "List application routes"}, {"test", "Build and run application tests"}}},
        {"operations", {{"down", "Put the application into maintenance mode"}, {"up", "Bring the application out of maintenance mode"},
                        {"queue:work", "Process jobs on a queue"}, {"schedule:run", "Run scheduled commands"}}},
    };
    for (const auto &[header, cmds] : groups) {
        std::cout << "  " << term::yellow(header) << "\n";
        for (const auto &cmd : cmds) {
            auto padded = cmd.name;
            padded.resize(std::max(padded.size(), size_t(22)), ' ');
            std::cout << "    " << term::green(cmd.name) << std::string(22 - std::min(cmd.name.size(), size_t(22)), ' ')
                      << cmd.desc << '\n';
        }
        std::cout << '\n';
    }
}
} // namespace
int main(int argc, char **argv) {
    CLI::App cli{"Caramel — independent native C++ web framework"};
    cli.set_version_flag("--version", "Caramel 0.1.0");
    cli.require_subcommand(1);
    cli.set_help_flag();
    bool show_help = false;
    cli.add_flag("-h,--help", show_help, "Show help");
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
    // --- make:job ---
    std::string job_name;
    auto *make_job_cmd =
        cli.add_subcommand("make-job", "Create a queued job")->alias("make:job");
    make_job_cmd->add_option("name", job_name)->required();
    // --- make:migration ---
    std::string migration_name;
    auto *make_mig_cmd =
        cli.add_subcommand("make-migration", "Create a database migration")->alias("make:migration");
    make_mig_cmd->add_option("name", migration_name)->required();
    // --- make:policy ---
    std::string policy_name;
    auto *make_policy_cmd =
        cli.add_subcommand("make-policy", "Create an authorization policy")->alias("make:policy");
    make_policy_cmd->add_option("name", policy_name)->required();
    // --- make:seeder ---
    std::string seeder_name;
    auto *make_seeder_cmd =
        cli.add_subcommand("make-seeder", "Create a database seeder")->alias("make:seeder");
    make_seeder_cmd->add_option("name", seeder_name)->required();
    // --- config:cache ---
    auto *config_cache_cmd =
        cli.add_subcommand("config-cache", "Serialize config to bootstrap/cache/config.json")->alias("config:cache");
    // --- config:clear ---
    auto *config_clear_cmd =
        cli.add_subcommand("config-clear", "Remove the configuration cache")->alias("config:clear");
    // --- optimize ---
    auto *optimize_cmd =
        cli.add_subcommand("optimize", "Cache configuration and other framework resources");
    // --- optimize:clear ---
    auto *optimize_clear_cmd =
        cli.add_subcommand("optimize-clear", "Remove all optimization caches")->alias("optimize:clear");
    // --- queue:work ---
    auto *queue_work_cmd =
        cli.add_subcommand("queue-work", "Process jobs on a queue")->alias("queue:work");
    // --- schedule:run ---
    auto *schedule_run_cmd =
        cli.add_subcommand("schedule-run", "Run scheduled commands")->alias("schedule:run");
    // --- db:seed ---
    auto *db_seed_cmd =
        cli.add_subcommand("db-seed", "Seed the database with records")->alias("db:seed");
    // --- tinker ---
    auto *tinker_cmd =
        cli.add_subcommand("tinker", "Interactive application shell");
    try {
        cli.parse(argc, argv);
        if (show_help) { print_help(cli); return 0; }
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
            std::cout << '\n' << caramel::term::bg_yellow("  WARN  ") << " Application is now in maintenance mode.\n";
            return 0;
        }
        if (*up_cmd) {
            const auto down_path = options.root / "storage" / "framework" / "down";
            if (fs::exists(down_path)) {
                fs::remove(down_path);
                std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Application is now live.\n";
            } else {
                std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Application is already live.\n";
            }
            return 0;
        }
        if (*make_job_cmd)
            caramel::console::make_job(options.root, job_name);
        if (*make_mig_cmd)
            caramel::console::make_migration(options.root, migration_name);
        if (*make_policy_cmd)
            caramel::console::make_policy(options.root, policy_name);
        if (*make_seeder_cmd)
            caramel::console::make_seeder(options.root, seeder_name);
        if (*config_cache_cmd) {
            run_config_cache(options.root);
            return 0;
        }
        if (*config_clear_cmd) {
            run_config_clear(options.root);
            return 0;
        }
        if (*optimize_cmd) {
            run_config_cache(options.root);
            std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Framework optimized.\n";
            return 0;
        }
        if (*optimize_clear_cmd) {
            run_config_clear(options.root);
            std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Optimization caches cleared.\n";
            return 0;
        }
        if (*queue_work_cmd)
            return caramel::console::app_command(options.root, "queue:work");
        if (*schedule_run_cmd)
            return caramel::console::app_command(options.root, "schedule:run");
        if (*db_seed_cmd)
            return caramel::console::app_command(options.root, "db:seed");
        if (*tinker_cmd)
            return caramel::console::app_interactive(options.root, "tinker");
        return 0;
    } catch (const CLI::ParseError &error) {
        if (show_help || error.get_exit_code() == static_cast<int>(CLI::ExitCodes::RequiredError)) {
            print_help(cli);
            return show_help ? 0 : 1;
        }
        return cli.exit(error);
    } catch (const std::exception &error) {
        std::cerr << '\n' << caramel::term::bg_red("  ERROR ") << ' ' << error.what() << '\n';
        return 1;
    }
}
