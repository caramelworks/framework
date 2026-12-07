#include "generate.hpp"
#include "serve.hpp"
#include <CLI/CLI.hpp>
#include <caramel/config.hpp>
#include <caramel/support/json.hpp>
#include <caramel/support/terminal.hpp>
#include <algorithm>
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
// ---------------------------------------------------------------------------
// Package management: install / remove / packages
// ---------------------------------------------------------------------------
std::string read_file(const fs::path &p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}
void write_file(const fs::path &p, const std::string &content) {
    std::ofstream f(p);
    f.exceptions(std::ios::badbit | std::ios::failbit);
    f << content;
}

// Find the package source directory (local only for now).
fs::path resolve_package_path(const fs::path &app_root, const std::string &name) {
    namespace json = caramel::json;
    // 1. Check caramel.json repositories for local path override
    const auto manifest = app_root / "caramel.json";
    if (fs::is_regular_file(manifest)) {
        auto val = json::parse(read_file(manifest));
        auto repos = val.get("repositories");
        if (repos && repos->is_object()) {
            auto entry = repos->get("caramel/" + name);
            if (entry && entry->is_object()) {
                auto path_val = entry->get("path");
                if (path_val && path_val->is_string()) {
                    auto p = fs::path(path_val->as_string());
                    if (p.is_relative()) p = app_root / p;
                    if (fs::is_directory(p)) return p;
                }
            }
        }
    }
    // 2. Check sibling packages directory (monorepo layout)
    // Try relative to app root: ../packages/<name>
    auto sibling = app_root / ".." / "packages" / name;
    if (fs::is_directory(sibling)) return fs::canonical(sibling);
    // 3. Check CARAMEL_PACKAGES_DIR env var
    if (const char *env = std::getenv("CARAMEL_PACKAGES_DIR")) {
        auto env_path = fs::path(env) / name;
        if (fs::is_directory(env_path)) return fs::canonical(env_path);
    }
    // 4. Check relative to framework source (for development)
    auto framework_packages = fs::path(CARAMEL_SOURCE_SKELETON).parent_path().parent_path()
                              / ".." / "packages" / name;
    if (fs::is_directory(framework_packages)) return fs::canonical(framework_packages);
    return {};
}

// Insert text between markers in a file. If markers don't exist, append before EOF.
void insert_between_markers(const fs::path &file, const std::string &begin_marker,
                            const std::string &end_marker, const std::string &content,
                            const std::string &guard_text) {
    std::string text = read_file(file);
    // Don't insert if already present
    if (text.find(guard_text) != std::string::npos) return;
    auto begin_pos = text.find(begin_marker);
    auto end_pos = text.find(end_marker);
    if (begin_pos != std::string::npos && end_pos != std::string::npos) {
        auto insert_at = begin_pos + begin_marker.size();
        // Find end of line after begin marker
        auto eol = text.find('\n', insert_at);
        if (eol != std::string::npos && eol < end_pos)
            insert_at = eol + 1;
        text.insert(insert_at, content);
    } else {
        // Fallback: append before last line
        text += "\n" + content;
    }
    write_file(file, text);
}

// Remove lines containing guard_text between markers.
void remove_between_markers(const fs::path &file, const std::string &begin_marker,
                            const std::string &end_marker, const std::string &guard_text) {
    std::string text = read_file(file);
    auto begin_pos = text.find(begin_marker);
    auto end_pos = text.find(end_marker);
    if (begin_pos == std::string::npos || end_pos == std::string::npos) return;
    auto section_start = text.find('\n', begin_pos);
    if (section_start == std::string::npos || section_start >= end_pos) return;
    ++section_start;
    // Extract section, remove lines containing guard_text
    std::string section = text.substr(section_start, end_pos - section_start);
    std::string new_section;
    std::istringstream ss(section);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.find(guard_text) == std::string::npos)
            new_section += line + "\n";
    }
    // If only whitespace remains, clear the section
    if (new_section.find_first_not_of(" \t\n\r") == std::string::npos)
        new_section.clear();
    text.replace(section_start, end_pos - section_start, new_section);
    write_file(file, text);
}

struct PackageInfo {
    std::string name;        // e.g. "sanctum"
    std::string full_name;   // e.g. "caramel/sanctum"
    std::string version;
    std::string description;
    std::vector<std::string> providers;
    std::string config;
    std::vector<std::string> migrations;
    std::map<std::string, std::string> require;
};

PackageInfo read_package_info(const fs::path &pkg_dir) {
    namespace json = caramel::json;
    auto pkg_json_path = pkg_dir / "caramel-package.json";
    if (!fs::is_regular_file(pkg_json_path))
        throw std::runtime_error("Package metadata not found: " + pkg_json_path.string());
    auto val = json::parse(read_file(pkg_json_path));
    PackageInfo info;
    info.full_name = val["name"].as_string();
    // Extract short name: "caramel/sanctum" -> "sanctum"
    auto slash = info.full_name.rfind('/');
    info.name = (slash != std::string::npos) ? info.full_name.substr(slash + 1) : info.full_name;
    if (auto v = val.get("version")) info.version = v->as_string();
    if (auto v = val.get("description")) info.description = v->as_string();
    if (auto v = val.get("providers"); v && v->is_array())
        for (const auto &p : v->as_array()) info.providers.push_back(p.as_string());
    if (auto v = val.get("config"); v && v->is_string()) info.config = v->as_string();
    if (auto v = val.get("migrations"); v && v->is_array())
        for (const auto &m : v->as_array()) info.migrations.push_back(m.as_string());
    if (auto v = val.get("require"); v && v->is_object())
        for (const auto &[k, r] : v->as_object())
            if (k.starts_with("caramel/")) info.require[k] = r.as_string();
    return info;
}

int run_install(const fs::path &root, const std::string &pkg_name, bool is_dependency = false) {
    namespace term = caramel::term;
    namespace json = caramel::json;

    // Resolve package location
    auto pkg_dir = resolve_package_path(root, pkg_name);
    if (pkg_dir.empty())
        throw std::runtime_error("Package not found: " + pkg_name +
            "\n  Searched: ../packages/" + pkg_name + ", $CARAMEL_PACKAGES_DIR/" + pkg_name);

    auto info = read_package_info(pkg_dir);

    if (!is_dependency)
        std::cout << '\n' << term::bg_green("  INFO  ") << " Installing " << info.full_name << " v" << info.version << "...\n";

    // 1. Install dependencies first
    for (const auto &[dep_full, dep_ver] : info.require) {
        auto dep_name = dep_full.substr(dep_full.rfind('/') + 1);
        std::cout << "  " << term::dim("→ Requires " + dep_full + " — installing...") << "\n";
        run_install(root, dep_name, true);
    }

    // 2. Update caramel.json
    const auto manifest_path = root / "caramel.json";
    json::JsonValue manifest;
    if (fs::is_regular_file(manifest_path)) {
        manifest = json::parse(read_file(manifest_path));
    } else {
        manifest = json::JsonValue(json::JsonObject{
            {"name", json::JsonValue("caramel-app")},
            {"require", json::JsonValue(json::JsonObject{})},
        });
    }
    manifest["require"][info.full_name] = json::JsonValue("^" + info.version);
    write_file(manifest_path, json::serialize(manifest));

    // 3. Wire CMakeLists.txt
    const auto cmake_path = root / "CMakeLists.txt";
    if (fs::is_regular_file(cmake_path)) {
        // Use SOURCE_DIR for local packages, GIT_REPOSITORY for remote
        std::string fetch_block;
        auto rel_path = fs::relative(pkg_dir, root).generic_string();
        fetch_block += "include(FetchContent)\n";
        fetch_block += "FetchContent_Declare(" + info.name +
                       " SOURCE_DIR \"${CMAKE_CURRENT_SOURCE_DIR}/" + rel_path + "\")\n";
        fetch_block += "FetchContent_MakeAvailable(" + info.name + ")\n";
        fetch_block += "target_link_libraries(caramel-app PRIVATE Caramel::" + info.name + ")\n";
        insert_between_markers(cmake_path, "# <<caramel-packages>>", "# <</caramel-packages>>",
                               fetch_block, "Caramel::" + info.name);
    }

    // 4. Register service providers in bootstrap/providers.cpp
    const auto providers_path = root / "bootstrap" / "providers.cpp";
    if (fs::is_regular_file(providers_path) && !info.providers.empty()) {
        // Add includes
        {
            std::string include_path = "caramel/" + info.name + "/service_provider.hpp";
            insert_between_markers(providers_path, "// <<caramel-providers>>", "// <</caramel-providers>>",
                                   "#include <" + include_path + ">\n", include_path);
        }
        // Add registration calls
        for (const auto &prov : info.providers) {
            std::string reg_line = "    app.provider<" + prov + ">();\n";
            insert_between_markers(providers_path, "// <<caramel-provider-registrations>>",
                                   "// <</caramel-provider-registrations>>", reg_line, prov);
        }
    }

    // 5. Publish config
    if (!info.config.empty()) {
        auto config_src = pkg_dir / "include" / "caramel" / info.name / info.config;
        if (!fs::is_regular_file(config_src))
            config_src = pkg_dir / info.config;
        auto config_dst = root / "config" / (info.name + ".hpp");
        if (fs::is_regular_file(config_src) && !fs::is_regular_file(config_dst)) {
            fs::create_directories(config_dst.parent_path());
            fs::copy_file(config_src, config_dst);
            std::cout << "  " << term::dim("→ Published config/" + info.name + ".hpp") << "\n";
        }
    }

    // 6. Publish migrations
    if (!info.migrations.empty()) {
        auto stubs_dir = pkg_dir / "stubs";
        auto migrations_dir = root / "database" / "migrations";
        fs::create_directories(migrations_dir);
        auto now = std::chrono::system_clock::now();
        auto t = std::chrono::system_clock::to_time_t(now);
        char ts[20];
        std::strftime(ts, sizeof(ts), "%Y_%m_%d_%H%M%S", std::gmtime(&t));
        for (const auto &mig : info.migrations) {
            auto stub = stubs_dir / (mig + ".hpp");
            if (!fs::is_regular_file(stub)) stub = stubs_dir / (mig + ".cpp");
            auto dst = migrations_dir / (std::string(ts) + "_" + mig + ".hpp");
            // Check if migration already published (by name, ignoring timestamp)
            bool already_published = false;
            if (fs::is_directory(migrations_dir)) {
                for (const auto &entry : fs::directory_iterator(migrations_dir)) {
                    if (entry.path().filename().string().find(mig) != std::string::npos) {
                        already_published = true;
                        break;
                    }
                }
            }
            if (!already_published && fs::is_regular_file(stub)) {
                fs::copy_file(stub, dst);
                std::cout << "  " << term::dim("→ Published migration: " + mig) << "\n";
            }
        }
    }

    if (!is_dependency) {
        std::cout << '\n' << term::bg_green("  INFO  ") << " " << info.full_name << " installed successfully.\n";
        if (!info.migrations.empty())
            std::cout << "\n  " << term::dim("Run `caramel migrate` to run pending migrations.") << "\n";
    }
    return 0;
}

int run_remove(const fs::path &root, const std::string &pkg_name) {
    namespace term = caramel::term;
    namespace json = caramel::json;

    std::cout << '\n' << term::bg_yellow("  WARN  ") << " Removing caramel/" << pkg_name << "...\n";

    // 1. Remove from caramel.json
    const auto manifest_path = root / "caramel.json";
    if (fs::is_regular_file(manifest_path)) {
        auto manifest = json::parse(read_file(manifest_path));
        auto &req = manifest["require"].as_object();
        req.erase("caramel/" + pkg_name);
        write_file(manifest_path, json::serialize(manifest));
    }

    // 2. Remove from CMakeLists.txt
    const auto cmake_path = root / "CMakeLists.txt";
    if (fs::is_regular_file(cmake_path)) {
        remove_between_markers(cmake_path, "# <<caramel-packages>>", "# <</caramel-packages>>",
                               pkg_name);
        // Clean up include(FetchContent) if no packages remain
        auto cmake_text = read_file(cmake_path);
        if (cmake_text.find("FetchContent_Declare") == std::string::npos)
            remove_between_markers(cmake_path, "# <<caramel-packages>>", "# <</caramel-packages>>",
                                   "include(FetchContent)");
    }

    // 3. Remove from providers.cpp
    const auto providers_path = root / "bootstrap" / "providers.cpp";
    if (fs::is_regular_file(providers_path)) {
        remove_between_markers(providers_path, "// <<caramel-providers>>", "// <</caramel-providers>>",
                               pkg_name);
        remove_between_markers(providers_path, "// <<caramel-provider-registrations>>",
                               "// <</caramel-provider-registrations>>", pkg_name);
    }

    std::cout << '\n' << term::bg_green("  INFO  ") << " caramel/" << pkg_name << " removed.\n";
    std::cout << "  " << term::dim("Published config and migrations were kept.") << "\n";
    return 0;
}

int run_packages(const fs::path &root) {
    namespace term = caramel::term;
    namespace json = caramel::json;
    const auto manifest_path = root / "caramel.json";
    if (!fs::is_regular_file(manifest_path)) {
        std::cout << '\n' << term::dim("  No packages installed.") << "\n";
        return 0;
    }
    auto manifest = json::parse(read_file(manifest_path));
    auto req = manifest.get("require");
    if (!req || !req->is_object() || req->as_object().empty()) {
        std::cout << '\n' << term::dim("  No packages installed.") << "\n";
        return 0;
    }
    std::cout << '\n' << "  " << term::yellow("Installed packages:") << "\n";
    for (const auto &[name, ver] : req->as_object()) {
        std::cout << "    " << term::green(name) << "  " << ver.as_string() << "\n";
    }
    std::cout << '\n';
    return 0;
}

// --- install:api scaffolding ---
int run_install_api(const fs::path &root) {
    namespace term = caramel::term;

    // Create routes/api.cpp
    const auto api_routes = root / "routes" / "api.cpp";
    if (fs::is_regular_file(api_routes)) {
        std::cout << '\n' << term::bg_red("  ERROR ") << " routes/api.cpp already exists.\n";
        return 1;
    }
    fs::create_directories(api_routes.parent_path());
    write_file(api_routes, R"(#include <caramel/http.hpp>

void api_routes(caramel::Application &app) {
    app.group("api", "/api", [](caramel::RouteGroup &api) {
        api.get("/user", [](const caramel::Request &req) {
            // Returns the authenticated user's info.
            // Requires a valid Sanctum token in the Authorization header.
            return caramel::Response::json({{"message", "Hello, authenticated user!"}});
        });
    });
}
)");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Created routes/api.cpp\n";

    // Install sanctum
    run_install(root, "sanctum");

    std::cout << '\n' << "  " << term::yellow("Next steps:") << "\n";
    std::cout << "  1. Add `void api_routes(caramel::Application &app);` declaration to bootstrap/app.cpp\n";
    std::cout << "  2. Call `api_routes(app);` in main() after web_routes(app)\n";
    std::cout << "  3. Run `caramel migrate` to create the personal_access_tokens table\n\n";
    return 0;
}

// --- install:broadcasting scaffolding ---
int run_install_broadcasting(const fs::path &root) {
    namespace term = caramel::term;

    const auto channels_routes = root / "routes" / "channels.cpp";
    if (fs::is_regular_file(channels_routes)) {
        std::cout << '\n' << term::bg_red("  ERROR ") << " routes/channels.cpp already exists.\n";
        return 1;
    }
    fs::create_directories(channels_routes.parent_path());
    write_file(channels_routes, R"(#include <caramel/http.hpp>
#include <caramel/broadcasting/broadcasting.hpp>

void channel_routes(caramel::broadcasting::BroadcastManager &broadcast) {
    // Define authorization callbacks for private/presence channels.
    broadcast.channel("orders.:id", [](const caramel::Request &req, const std::string &id) {
        // Return true if the user is authorized to listen on this channel.
        return true;
    });
}
)");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Created routes/channels.cpp\n";

    // Install reverb
    run_install(root, "reverb");

    std::cout << '\n' << "  " << term::yellow("Next steps:") << "\n";
    std::cout << "  1. Add `void channel_routes(...);` to bootstrap/app.cpp\n";
    std::cout << "  2. Configure broadcasting in config/broadcasting.hpp\n\n";
    return 0;
}

} // namespace
namespace {
struct CmdInfo { std::string name; std::string desc; };
using CmdGroup = std::pair<std::string, std::vector<CmdInfo>>;
const std::vector<CmdGroup> &command_groups() {
    static const std::vector<CmdGroup> groups = {
        {"Available commands", {{"about", "Display application information"}, {"new", "Create an application"},
                                {"serve", "Build and serve with automatic reload"},
                                {"tinker", "Interactive application shell"}, {"env", "Display the current environment"},
                                {"inspire", "Display an inspiring quote"}}},
        {"make", {{"make:cast", "Create a custom cast"}, {"make:channel", "Create a broadcast channel"},
                  {"make:class", "Create a new class"}, {"make:command", "Create a console command"},
                  {"make:controller", "Create an HTTP controller"}, {"make:enum", "Create an enum class"},
                  {"make:event", "Create an event class"}, {"make:exception", "Create an exception class"},
                  {"make:factory", "Create a model factory"}, {"make:interface", "Create an interface"},
                  {"make:job", "Create a queued job"}, {"make:listener", "Create an event listener"},
                  {"make:mail", "Create a mailable class"}, {"make:middleware", "Create a middleware"},
                  {"make:migration", "Create a database migration"}, {"make:model", "Create an Eloquent model"},
                  {"make:notification", "Create a notification"}, {"make:observer", "Create a model observer"},
                  {"make:policy", "Create an authorization policy"}, {"make:provider", "Create a service provider"},
                  {"make:request", "Create a form request"}, {"make:resource", "Create an API resource"},
                  {"make:rule", "Create a validation rule"}, {"make:scope", "Create a query scope"},
                  {"make:seeder", "Create a database seeder"}, {"make:test", "Create a test file"},
                  {"make:view", "Create a Blade view template"}}},
        {"db", {{"migrate", "Run pending database migrations"}, {"migrate:fresh", "Drop all tables and re-migrate"},
                {"migrate:refresh", "Roll back and re-run all migrations"},
                {"migrate:reset", "Roll back all database migrations"}, {"migrate:rollback", "Roll back the last migration batch"},
                {"migrate:status", "Show migration status"}, {"db:seed", "Seed the database with records"},
                {"db:show", "Display database information"}, {"db:table", "Display table information"},
                {"db:wipe", "Drop all tables, views, and types"}, {"model:show", "Show information about a model"}}},
        {"cache & config", {{"cache:clear", "Flush the application cache"}, {"config:cache", "Serialize configuration"},
                    {"config:clear", "Remove the configuration cache"}, {"optimize", "Cache framework resources"},
                    {"optimize:clear", "Remove all optimization caches"}, {"view:clear", "Clear compiled views"}}},
        {"route & test", {{"route:cache", "Create a route cache file"}, {"route:clear", "Remove the route cache file"},
                        {"route:list", "List application routes"}, {"test", "Build and run application tests"}}},
        {"packages", {{"install", "Install a package"}, {"remove", "Remove a package"},
                       {"packages", "List installed packages"}, {"install:api", "Install API routes and Sanctum"},
                       {"install:broadcasting", "Install broadcasting and Reverb"}}},
        {"security", {{"key:generate", "Set the application encryption key"}}},
        {"operations", {{"down", "Put the application into maintenance mode"}, {"up", "Bring the application out of maintenance mode"},
                        {"queue:clear", "Delete all jobs from the queue"}, {"queue:failed", "List failed queue jobs"},
                        {"queue:restart", "Restart queue worker daemons"}, {"queue:retry", "Retry a failed queue job"},
                        {"queue:work", "Process jobs on a queue"},
                        {"schedule:list", "List all scheduled tasks"}, {"schedule:run", "Run scheduled commands"},
                        {"schedule:test", "Run a scheduled task"}, {"schedule:work", "Start the schedule worker"},
                        {"storage:link", "Create public/storage symlink"}, {"vendor:publish", "Publish vendor package assets"},
                        {"event:list", "List application events"}}},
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
    // --- make:observer ---
    std::string observer_name;
    auto *make_observer_cmd =
        cli.add_subcommand("make-observer", "Create a model observer")->alias("make:observer");
    make_observer_cmd->add_option("name", observer_name)->required();
    // --- make:scope ---
    std::string scope_name;
    auto *make_scope_cmd =
        cli.add_subcommand("make-scope", "Create a query scope")->alias("make:scope");
    make_scope_cmd->add_option("name", scope_name)->required();
    // --- make:cast ---
    std::string cast_name;
    auto *make_cast_cmd =
        cli.add_subcommand("make-cast", "Create a custom cast")->alias("make:cast");
    make_cast_cmd->add_option("name", cast_name)->required();
    // --- make:class ---
    std::string class_name;
    auto *make_class_cmd =
        cli.add_subcommand("make-class", "Create a new class")->alias("make:class");
    make_class_cmd->add_option("name", class_name)->required();
    // --- make:enum ---
    std::string enum_name;
    auto *make_enum_cmd =
        cli.add_subcommand("make-enum", "Create an enum class")->alias("make:enum");
    make_enum_cmd->add_option("name", enum_name)->required();
    // --- make:interface ---
    std::string interface_name;
    auto *make_interface_cmd =
        cli.add_subcommand("make-interface", "Create an interface (abstract class)")->alias("make:interface");
    make_interface_cmd->add_option("name", interface_name)->required();
    // --- make:view ---
    std::string view_name;
    auto *make_view_cmd =
        cli.add_subcommand("make-view", "Create a Blade view template")->alias("make:view");
    make_view_cmd->add_option("name", view_name)->required();
    // --- about ---
    auto *about_cmd = cli.add_subcommand("about", "Display basic information about the application");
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
    // --- queue:failed ---
    auto *queue_failed_cmd =
        cli.add_subcommand("queue-failed", "List all failed queue jobs")->alias("queue:failed");
    // --- queue:retry ---
    std::string retry_id;
    auto *queue_retry_cmd =
        cli.add_subcommand("queue-retry", "Retry a failed queue job")->alias("queue:retry");
    queue_retry_cmd->add_option("id", retry_id, "Job ID or 'all'")->required();
    // --- queue:restart ---
    auto *queue_restart_cmd =
        cli.add_subcommand("queue-restart", "Restart queue worker daemons")->alias("queue:restart");
    // --- queue:clear ---
    auto *queue_clear_cmd =
        cli.add_subcommand("queue-clear", "Delete all jobs from the queue")->alias("queue:clear");
    // --- schedule:list ---
    auto *schedule_list_cmd =
        cli.add_subcommand("schedule-list", "List all scheduled tasks")->alias("schedule:list");
    // --- schedule:work ---
    auto *schedule_work_cmd =
        cli.add_subcommand("schedule-work", "Start the schedule worker")->alias("schedule:work");
    // --- schedule:test ---
    auto *schedule_test_cmd =
        cli.add_subcommand("schedule-test", "Run a scheduled task")->alias("schedule:test");
    // --- migrate:refresh ---
    auto *migrate_refresh_cmd =
        cli.add_subcommand("migrate-refresh", "Roll back and re-run all migrations")->alias("migrate:refresh");
    // --- model:show ---
    std::string model_show_name;
    auto *model_show_cmd =
        cli.add_subcommand("model-show", "Show information about a model")->alias("model:show");
    model_show_cmd->add_option("model", model_show_name)->required();
    // --- event:list ---
    auto *event_list_cmd =
        cli.add_subcommand("event-list", "List application events and listeners")->alias("event:list");
    // --- db:show ---
    auto *db_show_cmd =
        cli.add_subcommand("db-show", "Display information about the database")->alias("db:show");
    // --- db:table ---
    std::string db_table_name;
    auto *db_table_cmd =
        cli.add_subcommand("db-table", "Display information about a database table")->alias("db:table");
    db_table_cmd->add_option("table", db_table_name)->required();
    // --- vendor:publish ---
    auto *vendor_publish_cmd =
        cli.add_subcommand("vendor-publish", "Publish vendor package assets")->alias("vendor:publish");
    // --- list (with optional filter, e.g. "caramel list make") ---
    std::string install_pkg_name;
    auto *install_cmd = cli.add_subcommand("install", "Install a package");
    install_cmd->add_option("package", install_pkg_name)->required();
    std::string remove_pkg_name;
    auto *remove_cmd = cli.add_subcommand("remove", "Remove a package");
    remove_cmd->add_option("package", remove_pkg_name)->required();
    auto *packages_cmd = cli.add_subcommand("packages", "List installed packages");
    auto *install_api_cmd = cli.add_subcommand("install-api", "Install API routes and Sanctum")->alias("install:api");
    auto *install_broadcasting_cmd = cli.add_subcommand("install-broadcasting", "Install broadcasting and Reverb")->alias("install:broadcasting");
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
        if (*make_observer_cmd)
            caramel::console::make_observer(options.root, observer_name);
        if (*make_scope_cmd)
            caramel::console::make_scope(options.root, scope_name);
        if (*make_cast_cmd)
            caramel::console::make_cast(options.root, cast_name);
        if (*make_class_cmd)
            caramel::console::make_class(options.root, class_name);
        if (*make_enum_cmd)
            caramel::console::make_enum(options.root, enum_name);
        if (*make_interface_cmd)
            caramel::console::make_interface(options.root, interface_name);
        if (*make_view_cmd)
            caramel::console::make_view(options.root, view_name);
        if (*about_cmd) {
            std::cout << '\n' << caramel::term::bg_green("  INFO  ") << " Caramel Framework\n\n"
                      << "  Version .............. 1.0.0\n"
                      << "  C++ Standard ......... C++23\n"
                      << "  Environment .......... " << (std::getenv("APP_ENV") ? std::getenv("APP_ENV") : "production") << "\n"
                      << "  Debug Mode ........... " << (std::getenv("APP_DEBUG") ? std::getenv("APP_DEBUG") : "false") << "\n"
                      << "  Root Path ............ " << options.root.string() << "\n\n";
            return 0;
        }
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
        if (*queue_failed_cmd)
            return caramel::console::app_command(options.root, "queue:failed");
        if (*queue_retry_cmd)
            return caramel::console::app_command(options.root, "queue:retry " + retry_id);
        if (*queue_restart_cmd)
            return caramel::console::app_command(options.root, "queue:restart");
        if (*queue_clear_cmd)
            return caramel::console::app_command(options.root, "queue:clear");
        if (*schedule_list_cmd)
            return caramel::console::app_command(options.root, "schedule:list");
        if (*schedule_work_cmd)
            return caramel::console::app_command(options.root, "schedule:work");
        if (*schedule_test_cmd)
            return caramel::console::app_command(options.root, "schedule:test");
        if (*migrate_refresh_cmd)
            return caramel::console::app_command(options.root, "migrate:refresh");
        if (*model_show_cmd)
            return caramel::console::app_command(options.root, "model:show " + model_show_name);
        if (*event_list_cmd)
            return caramel::console::app_command(options.root, "event:list");
        if (*db_show_cmd)
            return caramel::console::app_command(options.root, "db:show");
        if (*db_table_cmd)
            return caramel::console::app_command(options.root, "db:table " + db_table_name);
        if (*vendor_publish_cmd)
            return caramel::console::app_command(options.root, "vendor:publish");
        if (*install_cmd)
            return run_install(options.root, install_pkg_name);
        if (*remove_cmd)
            return run_remove(options.root, remove_pkg_name);
        if (*packages_cmd)
            return run_packages(options.root);
        if (*install_api_cmd)
            return run_install_api(options.root);
        if (*install_broadcasting_cmd)
            return run_install_broadcasting(options.root);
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
