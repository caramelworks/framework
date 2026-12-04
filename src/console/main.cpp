#include "generate.hpp"
#include "serve.hpp"
#include <CLI/CLI.hpp>
#include <caramel/config.hpp>
#include <caramel/support/terminal.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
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
struct CmdInfo { std::string name; std::string desc; };
using CmdGroup = std::pair<std::string, std::vector<CmdInfo>>;
const std::vector<CmdGroup> &command_groups() {
    static const std::vector<CmdGroup> groups = {
        {"Available commands", {{"new", "Create an application"}, {"serve", "Build and serve with automatic reload"},
                                {"tinker", "Interactive application shell"}, {"env", "Display the current environment"},
                                {"inspire", "Display an inspiring quote"}}},
        {"make", {{"make:channel", "Create a broadcast channel"}, {"make:command", "Create a console command"},
                  {"make:controller", "Create an HTTP controller"}, {"make:event", "Create an event class"},
                  {"make:exception", "Create an exception class"}, {"make:factory", "Create a model factory"},
                  {"make:job", "Create a queued job"}, {"make:listener", "Create an event listener"},
                  {"make:mail", "Create a mailable class"}, {"make:middleware", "Create a middleware"},
                  {"make:migration", "Create a database migration"}, {"make:model", "Create an Eloquent model"},
                  {"make:notification", "Create a notification"}, {"make:policy", "Create an authorization policy"},
                  {"make:provider", "Create a service provider"}, {"make:request", "Create a form request"},
                  {"make:resource", "Create an API resource"}, {"make:rule", "Create a validation rule"},
                  {"make:seeder", "Create a database seeder"}, {"make:test", "Create a test file"}}},
        {"db", {{"migrate", "Run pending database migrations"}, {"migrate:fresh", "Drop all tables and re-migrate"},
                {"migrate:reset", "Roll back all database migrations"}, {"migrate:rollback", "Roll back the last migration batch"},
                {"migrate:status", "Show migration status"}, {"db:seed", "Seed the database with records"},
                {"db:wipe", "Drop all tables, views, and types"}}},
        {"cache & config", {{"cache:clear", "Flush the application cache"}, {"config:cache", "Serialize configuration"},
                    {"config:clear", "Remove the configuration cache"}, {"optimize", "Cache framework resources"},
                    {"optimize:clear", "Remove all optimization caches"}, {"view:clear", "Clear compiled views"}}},
        {"route & test", {{"route:cache", "Create a route cache file"}, {"route:clear", "Remove the route cache file"},
                        {"route:list", "List application routes"}, {"test", "Build and run application tests"}}},
        {"security", {{"key:generate", "Set the application encryption key"}}},
        {"operations", {{"down", "Put the application into maintenance mode"}, {"up", "Bring the application out of maintenance mode"},
                        {"queue:work", "Process jobs on a queue"}, {"schedule:run", "Run scheduled commands"},
                        {"storage:link", "Create public/storage symlink"}}},
    };
    return groups;
}
void print_commands(const std::vector<CmdGroup> &groups) {
    namespace term = caramel::term;
    for (const auto &[header, cmds] : groups) {
        std::cout << "  " << term::yellow(header) << "\n";
        for (const auto &cmd : cmds) {
            std::cout << "    " << term::green(cmd.name)
                      << std::string(22 - std::min(cmd.name.size(), size_t(22)), ' ')
                      << cmd.desc << '\n';
        }
        std::cout << '\n';
    }
}
void print_help(const std::string &filter = "") {
    namespace term = caramel::term;
    std::cout << '\n' << "  " << term::bold(term::green("Caramel Framework")) << " " << term::dim("0.1.0") << "\n\n";
    if (filter.empty()) {
        std::cout << "  " << term::yellow("Usage:") << "\n";
        std::cout << "    caramel [options] <command> [arguments]\n\n";
        std::cout << "  " << term::yellow("Options:") << "\n";
        std::cout << "    " << term::green("--help") << "         Show this help message\n";
        std::cout << "    " << term::green("--version") << "      Display version\n";
        std::cout << "    " << term::green("--app") << " <path>   Application directory\n\n";
        print_commands(command_groups());
    } else {
        // Filter: show groups whose header matches, or commands matching the prefix
        std::vector<CmdGroup> filtered;
        for (const auto &[header, cmds] : command_groups()) {
            if (header == filter || header.starts_with(filter)) {
                // Entire group matches
                filtered.push_back({header, cmds});
                continue;
            }
            std::vector<CmdInfo> matching;
            for (const auto &cmd : cmds)
                if (cmd.name.starts_with(filter + ":") || cmd.name.starts_with(filter + "-") || cmd.name == filter)
                    matching.push_back(cmd);
            if (!matching.empty())
                filtered.push_back({header, std::move(matching)});
        }
        if (filtered.empty()) {
            std::cout << "  " << term::yellow("No commands found matching \"" + filter + "\"") << "\n\n";
        } else {
            print_commands(filtered);
        }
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
    // --- make:event ---
    std::string event_name;
    auto *make_event_cmd =
        cli.add_subcommand("make-event", "Create an event class")->alias("make:event");
    make_event_cmd->add_option("name", event_name)->required();
    // --- make:listener ---
    std::string listener_name;
    auto *make_listener_cmd =
        cli.add_subcommand("make-listener", "Create an event listener")->alias("make:listener");
    make_listener_cmd->add_option("name", listener_name)->required();
    // --- make:mail ---
    std::string mail_name;
    auto *make_mail_cmd =
        cli.add_subcommand("make-mail", "Create a mailable class")->alias("make:mail");
    make_mail_cmd->add_option("name", mail_name)->required();
    // --- make:notification ---
    std::string notification_name;
    auto *make_notification_cmd =
        cli.add_subcommand("make-notification", "Create a notification")->alias("make:notification");
    make_notification_cmd->add_option("name", notification_name)->required();
    // --- make:rule ---
    std::string rule_name;
    auto *make_rule_cmd =
        cli.add_subcommand("make-rule", "Create a validation rule")->alias("make:rule");
    make_rule_cmd->add_option("name", rule_name)->required();
    // --- make:exception ---
    std::string exception_name;
    auto *make_exception_cmd =
        cli.add_subcommand("make-exception", "Create an exception class")->alias("make:exception");
    make_exception_cmd->add_option("name", exception_name)->required();
    // --- make:channel ---
    std::string channel_name;
    auto *make_channel_cmd =
        cli.add_subcommand("make-channel", "Create a broadcast channel")->alias("make:channel");
    make_channel_cmd->add_option("name", channel_name)->required();
    // --- make:factory ---
    std::string factory_name;
    auto *make_factory_cmd =
        cli.add_subcommand("make-factory", "Create a model factory")->alias("make:factory");
    make_factory_cmd->add_option("name", factory_name)->required();
    // --- make:request ---
    std::string request_name;
    auto *make_request_cmd =
        cli.add_subcommand("make-request", "Create a form request")->alias("make:request");
    make_request_cmd->add_option("name", request_name)->required();
    // --- make:resource ---
    std::string resource_name;
    auto *make_resource_cmd =
        cli.add_subcommand("make-resource", "Create an API resource")->alias("make:resource");
    make_resource_cmd->add_option("name", resource_name)->required();
    // --- key:generate ---
    auto *key_generate_cmd =
        cli.add_subcommand("key-generate", "Set the application encryption key")->alias("key:generate");
    // --- db:wipe ---
    auto *db_wipe_cmd =
        cli.add_subcommand("db-wipe", "Drop all tables, views, and types")->alias("db:wipe");
    // --- migrate:reset ---
    auto *migrate_reset_cmd =
        cli.add_subcommand("migrate-reset", "Roll back all database migrations")->alias("migrate:reset");
    // --- route:cache ---
    auto *route_cache_cmd =
        cli.add_subcommand("route-cache", "Create a route cache file")->alias("route:cache");
    // --- route:clear ---
    auto *route_clear_cmd =
        cli.add_subcommand("route-clear", "Remove the route cache file")->alias("route:clear");
    // --- env ---
    auto *env_cmd = cli.add_subcommand("env", "Display the current environment");
    // --- inspire ---
    auto *inspire_cmd = cli.add_subcommand("inspire", "Display an inspiring quote");
    // --- storage:link ---
    auto *storage_link_cmd =
        cli.add_subcommand("storage-link", "Create the public/storage symlink")->alias("storage:link");
    // --- migrate:status ---
    auto *migrate_status_cmd =
        cli.add_subcommand("migrate-status", "Show the status of each migration")->alias("migrate:status");
    // --- migrate:fresh ---
    auto *migrate_fresh_cmd =
        cli.add_subcommand("migrate-fresh", "Drop all tables and re-run all migrations")->alias("migrate:fresh");
    // --- cache:clear ---
    auto *cache_clear_cmd =
        cli.add_subcommand("cache-clear", "Flush the application cache")->alias("cache:clear");
    // --- view:clear ---
    auto *view_clear_cmd =
        cli.add_subcommand("view-clear", "Clear all compiled view files")->alias("view:clear");
    // --- list (with optional filter, e.g. "caramel list make") ---
    std::string list_filter;
    auto *list_cmd = cli.add_subcommand("list", "List commands (optionally filtered by prefix)");
    list_cmd->add_option("filter", list_filter, "Command group prefix (e.g. make, db, migrate)");
    // --- make (shortcut for "list make") ---
    auto *make_group_cmd = cli.add_subcommand("make", "List all make:* commands");
    // Re-enable help on each subcommand (parent help was disabled for custom global help).
    for (auto *sub : cli.get_subcommands({}))
        sub->set_help_flag("-h,--help", "Show help");
    try {
        cli.parse(argc, argv);
        if (show_help) { print_help(); return 0; }
        if (*list_cmd) { print_help(list_filter); return 0; }
        if (*make_group_cmd) { print_help("make"); return 0; }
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
        if (*make_event_cmd)
            caramel::console::make_event(options.root, event_name);
        if (*make_listener_cmd)
            caramel::console::make_listener(options.root, listener_name);
        if (*make_mail_cmd)
            caramel::console::make_mail(options.root, mail_name);
        if (*make_notification_cmd)
            caramel::console::make_notification(options.root, notification_name);
        if (*make_rule_cmd)
            caramel::console::make_rule(options.root, rule_name);
        if (*make_exception_cmd)
            caramel::console::make_exception(options.root, exception_name);
        if (*make_channel_cmd)
            caramel::console::make_channel(options.root, channel_name);
        if (*make_factory_cmd)
            caramel::console::make_factory(options.root, factory_name);
        if (*make_request_cmd)
            caramel::console::make_request(options.root, request_name);
        if (*make_resource_cmd)
            caramel::console::make_resource(options.root, resource_name);
        if (*key_generate_cmd) {
            // Generate 32 random bytes and base64-encode for APP_KEY.
            std::random_device rd;
            std::mt19937 gen(rd());
            std::uniform_int_distribution<int> dist(0, 255);
            unsigned char key[32];
            for (auto &b : key) b = static_cast<unsigned char>(dist(gen));
            static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string encoded;
            int i = 0;
            for (; i + 2 < 32; i += 3) {
                int n = (key[i] << 16) | (key[i+1] << 8) | key[i+2];
                encoded += b64[(n >> 18) & 63];
                encoded += b64[(n >> 12) & 63];
                encoded += b64[(n >> 6) & 63];
                encoded += b64[n & 63];
            }
            if (i + 1 == 32) {  // 1 remaining byte
                int n = key[i] << 16;
                encoded += b64[(n >> 18) & 63];
                encoded += b64[(n >> 12) & 63];
                encoded += "==";
            } else if (i + 2 == 32) {  // 2 remaining bytes
                int n = (key[i] << 16) | (key[i+1] << 8);
                encoded += b64[(n >> 18) & 63];
                encoded += b64[(n >> 12) & 63];
                encoded += b64[(n >> 6) & 63];
                encoded += '=';
            }
            const std::string new_key = "base64:" + encoded;
            const auto env_path = options.root / ".env";
            std::string contents;
            if (fs::is_regular_file(env_path)) {
                std::ifstream f(env_path);
                contents.assign(std::istreambuf_iterator<char>(f), {});
            }
            const std::string marker = "APP_KEY=";
            auto pos = contents.find(marker);
            if (pos != std::string::npos) {
                auto eol = contents.find('\n', pos);
                contents.replace(pos, (eol == std::string::npos ? contents.size() : eol) - pos,
                                 marker + new_key);
            } else {
                if (!contents.empty() && contents.back() != '\n') contents += '\n';
                contents += marker + new_key + '\n';
            }
            std::ofstream out(env_path);
            out.exceptions(std::ios::badbit | std::ios::failbit);
            out << contents;
            std::cout << '\n' << caramel::term::bg_green("  INFO  ")
                      << " Application key set successfully.\n";
            return 0;
        }
        if (*db_wipe_cmd)
            return caramel::console::app_command(options.root, "db:wipe");
        if (*migrate_reset_cmd)
            return caramel::console::app_command(options.root, "migrate:reset");
        if (*route_cache_cmd)
            return caramel::console::app_command(options.root, "route:cache");
        if (*route_clear_cmd) {
            const auto cache_file = options.root / "bootstrap" / "cache" / "routes.json";
            std::error_code ec;
            if (fs::remove(cache_file, ec))
                std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Route cache cleared.\n";
            else
                std::cout << '\n' << caramel::term::bg_yellow("  WARN  ") << " No route cache to clear.\n";
            return 0;
        }
        if (*env_cmd) {
            const char *env = std::getenv("APP_ENV");
            std::cout << '\n' << caramel::term::bg_green("  INFO  ")
                      << " The application environment is " << caramel::term::green(env ? env : "production") << "\n";
            return 0;
        }
        if (*inspire_cmd) {
            static const char *quotes[] = {
                "The best time to plant a tree was 20 years ago. The second best time is now.",
                "Simplicity is the ultimate sophistication. — Leonardo da Vinci",
                "Act only according to that maxim whereby you can, at the same time, will that it should become a universal law. — Immanuel Kant",
                "It is not the man who has too little, but the man who craves more, that is poor. — Seneca",
                "Well begun is half done. — Aristotle",
                "An unexamined life is not worth living. — Socrates",
                "I think, therefore I am. — Descartes",
                "The only way to do great work is to love what you do. — Steve Jobs",
            };
            std::srand(static_cast<unsigned>(std::time(nullptr)));
            std::cout << '\n' << "  " << caramel::term::dim("\"")
                      << caramel::term::green(quotes[std::rand() % 8])
                      << caramel::term::dim("\"") << "\n\n";
            return 0;
        }
        if (*storage_link_cmd) {
            const auto link = options.root / "public" / "storage";
            const auto target = options.root / "storage" / "app" / "public";
            fs::create_directories(target);
            if (fs::exists(link)) {
                std::cout << '\n' << caramel::term::bg_yellow("  WARN  ") << " The [public/storage] link already exists.\n";
            } else {
                fs::create_directory_symlink(fs::absolute(target), link);
                std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " The [public/storage] link has been connected to [storage/app/public].\n";
            }
            return 0;
        }
        if (*migrate_status_cmd)
            return caramel::console::app_command(options.root, "migrate:status");
        if (*migrate_fresh_cmd)
            return caramel::console::app_command(options.root, "migrate:fresh");
        if (*cache_clear_cmd)
            return caramel::console::app_command(options.root, "cache:clear");
        if (*view_clear_cmd) {
            const auto cache_dir = options.root / "storage" / "framework" / "views";
            std::error_code ec;
            int count = 0;
            if (fs::is_directory(cache_dir)) {
                for (const auto &entry : fs::directory_iterator(cache_dir)) {
                    fs::remove(entry.path(), ec);
                    if (!ec) ++count;
                }
            }
            std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Compiled views cleared (" << count << " files).\n";
            return 0;
        }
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
            print_help();
            return show_help ? 0 : 1;
        }
        return cli.exit(error);
    } catch (const std::exception &error) {
        std::cerr << '\n' << caramel::term::bg_red("  ERROR ") << ' ' << error.what() << '\n';
        return 1;
    }
}
