#include "generate.hpp"
#include <algorithm>
#include <filesystem>
#include <caramel/support/terminal.hpp>
#include <ctime>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace caramel::console {
void make_provider(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    if (name.empty() || name.front() < 'A' || name.front() > 'Z' ||
        name.find("__") != std::string::npos || !std::ranges::all_of(name, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                   c == '_';
        }))
        throw std::invalid_argument(
            "Provider name must be a simple C++ class name starting with A-Z");
    if (!fs::is_regular_file(root / "CMakeLists.txt") || !fs::is_directory(root / "bootstrap"))
        throw std::runtime_error("Run make:provider inside a Caramel application (or use --app)");
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "app/Providers");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Provider directory must stay inside the application");
    fs::create_directories(directory);
    const auto path = directory / (name + ".hpp");
    // C++23 noreplace uses exclusive creation, including against an existing symlink.
    std::ofstream output(path, std::ios::out | std::ios::noreplace);
    if (!output)
        throw std::runtime_error("Cannot create " + path.string() +
                                 "; file already exists or directory is not writable");
    try {
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output << "#pragma once\n#include <caramel/container.hpp>\n#include <caramel/http.hpp>\n\n"
                  "class "
               << name
               << " : public caramel::ServiceProvider {\n"
                  "  public:\n    void register_services(caramel::Container &services) override {\n"
                  "        // Register application services.\n        (void)services;\n    }\n"
                  "    void boot(caramel::Application &app) override {\n"
                  "        // Boot after every provider has registered.\n        (void)app;\n    "
                  "}\n};\n";
        output.close();
    } catch (...) {
        std::error_code error;
        fs::remove(path, error); // Only the file exclusively created by this command.
        throw;
    }
    std::cout << '\n' << term::bg_green("  INFO  ") << " Provider created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Providers/" << name << ".hpp\n\n"
              << term::dim("  Include it in bootstrap/providers.cpp and add app.provider<" + name + ">();") << '\n';
}

// ---------------------------------------------------------------------------
// Shared validation: name must be a valid C++ class name starting A-Z.
static void validate_class_name(const std::string &name) {
    if (name.empty() || name.front() < 'A' || name.front() > 'Z' ||
        name.find("__") != std::string::npos ||
        !std::ranges::all_of(name, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '_';
        }))
        throw std::invalid_argument(
            "Class name must start with A-Z and contain only alphanumerics/underscores");
}

// Check the app root heuristic.
static void check_app_root(const std::filesystem::path &root) {
    namespace fs = std::filesystem;
    if (!fs::is_regular_file(root / "CMakeLists.txt") || !fs::is_directory(root / "bootstrap"))
        throw std::runtime_error("Run this command inside a Caramel application (or use --app)");
}

// Write a file exclusively; create parent dirs. Cleans up on failure.
static void write_exclusive(const std::filesystem::path &path, const std::string &contents) {
    namespace fs = std::filesystem;
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::out | std::ios::noreplace);
    if (!out)
        throw std::runtime_error("Cannot create " + path.string() +
                                 "; file already exists or directory is not writable");
    try {
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << contents;
        out.close();
    } catch (...) {
        std::error_code ec;
        fs::remove(path, ec);
        throw;
    }
}

// Convert CamelCase class name to kebab-case command name, e.g. InspireCommand → inspire.
static std::string class_to_command_name(const std::string &name) {
    // Strip trailing "Command" suffix if present.
    std::string s = name;
    if (s.size() > 7 && s.ends_with("Command"))
        s = s.substr(0, s.size() - 7);
    // CamelCase → kebab-case.
    std::string result;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (std::isupper(static_cast<unsigned char>(s[i])) && i != 0)
            result += '-';
        result += static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    }
    return result;
}

// Convert CamelCase model name to snake_case table name, e.g. UserProfile → user_profiles.
static std::string class_to_table(const std::string &name) {
    std::string result;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (std::isupper(static_cast<unsigned char>(name[i])) && i != 0)
            result += '_';
        result += static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
    }
    // Naive pluralisation: append 's'.
    result += 's';
    return result;
}

void make_command(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "app/Console/Commands");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    const auto cmd_name = class_to_command_name(name);
    write_exclusive(path, "#pragma once\n"
                          "#include <caramel/console/command.hpp>\n"
                          "#include <string>\n\n"
                          "class " + name + " : public caramel::console::Command {\n"
                          "  public:\n"
                          "    std::string name() const override { return \"" + cmd_name + "\"; }\n"
                          "    std::string description() const override { return \"A new console command.\"; }\n\n"
                          "    // Declare arguments, options and flags here.\n"
                          "    void setup(caramel::console::CommandDef &def) override {\n"
                          "        (void)def;\n"
                          "        // def.add_argument(\"name\", name_, \"Who to greet\");\n"
                          "        // def.add_option(\"--count,-c\", count_, \"Times to repeat\", \"1\");\n"
                          "        // def.add_flag(\"--verbose,-v\", verbose_, \"Verbose output\");\n"
                          "    }\n\n"
                          "    int handle() override {\n"
                          "        line(\"Running " + cmd_name + "...\");\n"
                          "        return 0;\n"
                          "    }\n"
                          "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Command created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Console/Commands/" << name << ".hpp\n\n"
              << term::dim("  Register it in bootstrap/console.cpp: app.command<" + name + ">();") << '\n';
}

void make_controller(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "app/Http/Controllers");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    write_exclusive(path, "#pragma once\n"
                          "#include <caramel/http.hpp>\n\n"
                          "class " + name + " {\n"
                          "  public:\n"
                          "    caramel::Response index(const caramel::Request &request) {\n"
                          "        (void)request;\n"
                          "        return caramel::Response::text(\"" + name + "@index\");\n"
                          "    }\n"
                          "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Controller created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Http/Controllers/" << name << ".hpp\n\n"
              << term::dim("  Register routes in routes/web.cpp: app.get(\"/path\", &" + name + "::index);") << '\n';
}

void make_model(const std::filesystem::path &root, const std::string &name, bool migration) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    // Model goes in app/Models/<Name>.hpp
    const auto directory = fs::weakly_canonical(base / "app/Models");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto table = class_to_table(name);
    const auto path = directory / (name + ".hpp");
    write_exclusive(path, "#pragma once\n"
                          "#include <caramel/database/model.hpp>\n"
                          "#include <string>\n\n"
                          "class " + name + " : public caramel::db::Model<" + name + "> {\n"
                          "  public:\n"
                          "    static constexpr const char *table_name = \"" + table + "\";\n"
                          "    // Add typed attribute accessors here.\n"
                          "    // Example:\n"
                          "    //   std::string title() const { return get<std::string>(\"title\"); }\n"
                          "    //   void set_title(std::string v) { set(\"title\", std::move(v)); }\n"
                          "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Model created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Models/" << name << ".hpp\n";

    if (migration) {
        // Generate a timestamped migration file.
        const auto mig_dir = fs::weakly_canonical(base / "database/migrations");
        // Simple timestamp-like prefix using __DATE__ is not runtime-available;
        // use a fixed format based on current time via time().
        std::time_t now = std::time(nullptr);
        char ts[20];
        std::strftime(ts, sizeof(ts), "%Y%m%d%H%M%S", std::gmtime(&now));
        const std::string mig_name = std::string(ts) + "_create_" + table + "_table";
        const auto mig_path = mig_dir / (mig_name + ".hpp");
        write_exclusive(mig_path, "#pragma once\n"
                                  "#include <caramel/database/migration.hpp>\n\n"
                                  "class Create" + name + "sTable : public caramel::db::Migration {\n"
                                  "  public:\n"
                                  "    void up(caramel::db::Connection &conn) override {\n"
                                  "        caramel::db::Schema::create(conn, \"" + table + "\", [](auto &t) {\n"
                                  "            t.id();\n"
                                  "            // t.string(\"name\");\n"
                                  "            t.timestamps();\n"
                                  "        });\n"
                                  "    }\n"
                                  "    void down(caramel::db::Connection &conn) override {\n"
                                  "        caramel::db::Schema::drop_if_exists(conn, \"" + table + "\");\n"
                                  "    }\n"
                                  "};\n");
        std::cout << "  " << term::green("Created") << "  database/migrations/" << mig_name << ".hpp\n";
    }
}

void make_middleware(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "app/Http/Middleware");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    write_exclusive(path, "#pragma once\n"
                          "#include <caramel/http.hpp>\n\n"
                          "// Middleware function compatible with caramel::Application::Middleware.\n"
                          "// Register with: app.use(" + name + "::handle);\n"
                          "// Or per-group: group.middleware(" + name + "::handle);\n"
                          "struct " + name + " {\n"
                          "    static caramel::Response handle(\n"
                          "        const caramel::Request &request,\n"
                          "        const caramel::Application::Next &next) {\n"
                          "        (void)request;\n"
                          "        return next();\n"
                          "    }\n"
                          "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Middleware created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Http/Middleware/" << name << ".hpp\n\n"
              << term::dim("  Register it in bootstrap/app.cpp: app.use(" + name + "::handle);") << '\n';
}

void make_test(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "tests");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".cpp");
    write_exclusive(path,
        "// tests/" + name + ".cpp\n"
        "// Generated by: caramel make:test " + name + "\n"
        "#include <caramel/testing/console.hpp>\n"
        "#include <caramel/testing/http.hpp>\n"
        "#include <iostream>\n\n"
        "static int passed = 0, failed = 0;\n\n"
        "static void require(bool cond, const char *msg) {\n"
        "    if (cond) { ++passed; std::cout << \"  PASS: \" << msg << \"\\n\"; }\n"
        "    else       { ++failed; std::cerr << \"  FAIL: \" << msg << \"\\n\"; }\n"
        "}\n\n"
        "// ---------------------------------------------------------------------------\n"
        "// Tests\n"
        "// ---------------------------------------------------------------------------\n\n"
        "static void test_example() {\n"
        "    std::cout << \"--- Example ---\\n\";\n"
        "    require(true, \"example assertion\");\n"
        "}\n\n"
        "int main() {\n"
        "    test_example();\n\n"
        "    std::cout << \"\\nResult: \" << passed << \" passed, \" << failed << \" failed\\n\";\n"
        "    return failed == 0 ? 0 : 1;\n"
        "}\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Test created successfully.\n\n"
              << "  " << term::green("Created") << "  tests/" << name << ".cpp\n";
}

void make_job(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "app/Jobs");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    write_exclusive(path,
        "#pragma once\n"
        "#include <caramel/queue/queue.hpp>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    // Set any constructor arguments here.\n\n"
        "    void handle() {\n"
        "        // Execute the job logic here.\n"
        "    }\n"
        "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Job created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Jobs/" << name << ".hpp\n\n"
              << term::dim("  Dispatch with: app.make<caramel::Queue>().push(" + name + "{});") << '\n';
}

void make_migration(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    // name is a human migration description, e.g. "CreatePostsTable" or "add_title_to_posts"
    // Allow underscores and alphanumeric; convert to class name
    if (name.empty() ||
        !std::ranges::all_of(name, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '_';
        }))
        throw std::invalid_argument("Migration name must contain only alphanumerics and underscores");
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto mig_dir = fs::weakly_canonical(base / "database/migrations");
    const auto relative = mig_dir.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Migrations directory must stay inside the application");
    std::time_t now = std::time(nullptr);
    char ts[20];
    std::strftime(ts, sizeof(ts), "%Y%m%d%H%M%S", std::gmtime(&now));
    // Build class name: snake_case → CamelCase
    std::string class_name;
    bool next_upper = true;
    for (char c : name) {
        if (c == '_') { next_upper = true; }
        else if (next_upper) { class_name += static_cast<char>(std::toupper(static_cast<unsigned char>(c))); next_upper = false; }
        else { class_name += c; }
    }
    const std::string file_name = std::string(ts) + "_" + name;
    const auto path = mig_dir / (file_name + ".hpp");
    write_exclusive(path,
        "#pragma once\n"
        "#include <caramel/database/migration.hpp>\n\n"
        "class " + class_name + " : public caramel::db::Migration {\n"
        "  public:\n"
        "    void up(caramel::db::Connection &conn) override {\n"
        "        (void)conn;\n"
        "        // Apply schema changes here.\n"
        "    }\n"
        "    void down(caramel::db::Connection &conn) override {\n"
        "        (void)conn;\n"
        "        // Reverse schema changes here.\n"
        "    }\n"
        "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Migration created successfully.\n\n"
              << "  " << term::green("Created") << "  database/migrations/" << file_name << ".hpp\n";
}

void make_policy(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "app/Policies");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    // Strip trailing "Policy" for model name hint
    std::string model = name;
    if (model.size() > 6 && model.ends_with("Policy"))
        model = model.substr(0, model.size() - 6);
    write_exclusive(path,
        "#pragma once\n"
        "#include <caramel/auth/guard.hpp>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    // Return true if the authenticated user may perform the given action.\n"
        "    bool view_any(const caramel::auth::Authenticatable &user) {\n"
        "        (void)user;\n"
        "        return true;\n"
        "    }\n"
        "    bool view(const caramel::auth::Authenticatable &user) {\n"
        "        (void)user;\n"
        "        return true;\n"
        "    }\n"
        "    bool create(const caramel::auth::Authenticatable &user) {\n"
        "        (void)user;\n"
        "        return true;\n"
        "    }\n"
        "    bool update(const caramel::auth::Authenticatable &user) {\n"
        "        (void)user;\n"
        "        return true;\n"
        "    }\n"
        "    bool destroy(const caramel::auth::Authenticatable &user) {\n"
        "        (void)user;\n"
        "        return false;\n"
        "    }\n"
        "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Policy created successfully.\n\n"
              << "  " << term::green("Created") << "  app/Policies/" << name << ".hpp\n\n"
              << term::dim("  Register with Gate: gate.policy<" + model + ", " + name + ">();") << '\n';
}

void make_seeder(const std::filesystem::path &root, const std::string &name) {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / "database/seeders");
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    write_exclusive(path,
        "#pragma once\n"
        "#include <caramel/database/factory.hpp>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    void run(caramel::db::Connection &conn) {\n"
        "        (void)conn;\n"
        "        // Insert seed data here.\n"
        "    }\n"
        "};\n");
    std::cout << '\n' << term::bg_green("  INFO  ") << " Seeder created successfully.\n\n"
              << "  " << term::green("Created") << "  database/seeders/" << name << ".hpp\n";
}

// ---------------------------------------------------------------------------
// Generic stub generator for simple class files.
static void make_stub(const std::filesystem::path &root, const std::string &name,
                      const std::string &rel_dir, const std::string &kind,
                      const std::string &contents, const std::string &hint = "") {
    namespace fs = std::filesystem;
    validate_class_name(name);
    check_app_root(root);
    const auto base = fs::canonical(root);
    const auto directory = fs::weakly_canonical(base / rel_dir);
    const auto relative = directory.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Target directory must stay inside the application");
    const auto path = directory / (name + ".hpp");
    write_exclusive(path, contents);
    std::cout << '\n' << term::bg_green("  INFO  ") << " " << kind << " created successfully.\n\n"
              << "  " << term::green("Created") << "  " << rel_dir << "/" << name << ".hpp\n";
    if (!hint.empty())
        std::cout << '\n' << term::dim("  " + hint) << '\n';
}

void make_event(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Events", "Event",
        "#pragma once\n"
        "#include <string>\n\n"
        "// Dispatch with: dispatcher.dispatch(" + name + "{});\n"
        "// Listen with:  dispatcher.listen<" + name + ">([](const " + name + " &e) { ... });\n"
        "class " + name + " {\n"
        "  public:\n"
        "    // Add event data members here.\n"
        "    // std::string message;\n"
        "};\n");
}

void make_listener(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Listeners", "Listener",
        "#pragma once\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    // The event type is deduced from the parameter.\n"
        "    void handle(const auto &event) {\n"
        "        (void)event;\n"
        "        // Handle the event.\n"
        "    }\n"
        "};\n",
        "Register: dispatcher.listen<YourEvent>([l = " + name + "{}](const auto &e) { l.handle(e); });");
}

void make_mail(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Mail", "Mailable",
        "#pragma once\n"
        "#include <caramel/mail/mail.hpp>\n\n"
        "class " + name + " : public caramel::Mailable {\n"
        "  public:\n"
        "    caramel::Envelope envelope() const override {\n"
        "        caramel::Envelope env;\n"
        "        env.subject_(\"" + name + "\");\n"
        "        return env;\n"
        "    }\n"
        "    caramel::MailContent content() const override {\n"
        "        return caramel::MailContent::plain(\"Hello from " + name + "\");\n"
        "    }\n"
        "};\n",
        "Send with: caramel::Mail::send(" + name + "{});");
}

void make_notification(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Notifications", "Notification",
        "#pragma once\n"
        "#include <caramel/notifications/notification.hpp>\n"
        "#include <string>\n"
        "#include <vector>\n\n"
        "class " + name + " : public caramel::Notification {\n"
        "  public:\n"
        "    std::vector<std::string> via(const caramel::Notifiable &) const override {\n"
        "        return {caramel::Channel::MAIL};\n"
        "    }\n"
        "    caramel::MailMessage to_mail(const caramel::Notifiable &notifiable) const override {\n"
        "        caramel::MailMessage msg;\n"
        "        msg.subject_(\"" + name + "\").line(\"Hello!\");\n"
        "        return msg;\n"
        "    }\n"
        "};\n",
        "Send with: caramel::Notification_::send(user, " + name + "{});");
}

void make_rule(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Rules", "Validation rule",
        "#pragma once\n"
        "#include <string>\n\n"
        "// Custom validation rule.\n"
        "// Use in a Validator rules map as a custom check.\n"
        "class " + name + " {\n"
        "  public:\n"
        "    bool passes(const std::string &attribute, const std::string &value) const {\n"
        "        (void)attribute;\n"
        "        (void)value;\n"
        "        return true; // Your validation logic here.\n"
        "    }\n"
        "    std::string message() const {\n"
        "        return \"The :attribute is invalid.\";\n"
        "    }\n"
        "};\n");
}

void make_exception(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Exceptions", "Exception",
        "#pragma once\n"
        "#include <stdexcept>\n"
        "#include <string>\n\n"
        "class " + name + " : public std::runtime_error {\n"
        "  public:\n"
        "    using std::runtime_error::runtime_error;\n"
        "};\n");
}

void make_channel(const std::filesystem::path &root, const std::string &name) {
    // Broadcasting uses channel authorization callbacks, not a Channel base class.
    make_stub(root, name, "app/Broadcasting", "Broadcast channel",
        "#pragma once\n"
        "#include <caramel/broadcasting/broadcast.hpp>\n"
        "#include <string>\n\n"
        "// Register this channel's authorization in bootstrap/app.cpp:\n"
        "//   caramel::Broadcast::channel(\"" + name + ".*\", " + name + "::authorize);\n"
        "struct " + name + " {\n"
        "    static bool authorize(const std::string &channel_name,\n"
        "                          const std::string &user_id) {\n"
        "        (void)channel_name;\n"
        "        (void)user_id;\n"
        "        return true;\n"
        "    }\n"
        "};\n");
}

void make_factory(const std::filesystem::path &root, const std::string &name) {
    // Strip trailing "Factory" for the model hint.
    std::string model = name;
    if (model.size() > 7 && model.ends_with("Factory"))
        model = model.substr(0, model.size() - 7);
    make_stub(root, name, "database/factories", "Factory",
        "#pragma once\n"
        "#include <caramel/database/factory.hpp>\n\n"
        "class " + name + " : public caramel::db::Factory<" + name + "> {\n"
        "  public:\n"
        "    Attrs definition() override {\n"
        "        return {\n"
        "            {\"name\", faker.name()},\n"
        "            {\"email\", faker.email()},\n"
        "        };\n"
        "    }\n"
        "};\n",
        "Usage: " + name + " factory; auto instance = factory.create(conn);");
}

void make_request(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Http/Requests", "Form request",
        "#pragma once\n"
        "#include <caramel/validation/validator.hpp>\n"
        "#include <string>\n"
        "#include <unordered_map>\n"
        "#include <vector>\n\n"
        "class " + name + " : public caramel::FormRequest {\n"
        "  public:\n"
        "    using caramel::FormRequest::FormRequest;\n\n"
        "    bool authorize() const override { return true; }\n\n"
        "    Rules rules() const override {\n"
        "        return {\n"
        "            // {\"title\", {{\"required\", \"string\", \"max:255\"}}},\n"
        "        };\n"
        "    }\n"
        "};\n");
}

void make_resource(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Http/Resources", "Resource",
        "#pragma once\n"
        "#include <caramel/http.hpp>\n"
        "#include <string>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    static caramel::Response make(const caramel::db::Value &model) {\n"
        "        // Transform the model into a JSON resource.\n"
        "        (void)model;\n"
        "        return caramel::Response::json(R\"({\"id\":1})\");\n"
        "    }\n"
        "\n"
        "    static caramel::Response collection(const std::vector<caramel::db::Value> &models) {\n"
        "        // Transform a collection of models.\n"
        "        (void)models;\n"
        "        return caramel::Response::json(\"[]\");\n"
        "    }\n"
        "};\n");
}

void make_observer(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Observers", "Observer",
        "#pragma once\n"
        "#include <caramel/database/model.hpp>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    // void created(auto &model) {}\n"
        "    // void updated(auto &model) {}\n"
        "    // void deleted(auto &model) {}\n"
        "    // void restored(auto &model) {}\n"
        "    // void force_deleted(auto &model) {}\n"
        "};\n");
}

void make_scope(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Scopes", "Scope",
        "#pragma once\n"
        "#include <caramel/database/model.hpp>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    template<typename Builder>\n"
        "    void apply(Builder &builder) {\n"
        "        // builder.where(\"column\", value);\n"
        "    }\n"
        "};\n");
}

void make_cast(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Casts", "Cast",
        "#pragma once\n"
        "#include <caramel/database/model.hpp>\n"
        "#include <string>\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    static std::string get(const caramel::db::Value &value) {\n"
        "        return caramel::db::as_text(value);\n"
        "    }\n\n"
        "    static caramel::db::Value set(const std::string &value) {\n"
        "        return caramel::db::Value{value};\n"
        "    }\n"
        "};\n");
}

void make_class(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app", "Class",
        "#pragma once\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    " + name + "() = default;\n"
        "};\n");
}

void make_enum(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Enums", "Enum",
        "#pragma once\n"
        "#include <cstdint>\n\n"
        "enum class " + name + " : uint8_t {\n"
        "    // Define your enum values here.\n"
        "};\n");
}

void make_interface(const std::filesystem::path &root, const std::string &name) {
    make_stub(root, name, "app/Contracts", "Interface",
        "#pragma once\n\n"
        "class " + name + " {\n"
        "  public:\n"
        "    virtual ~" + name + "() = default;\n"
        "};\n");
}

void make_view(const std::filesystem::path &root, const std::string &name) {
    // Views go into resources/views as .blade.html files
    namespace fs = std::filesystem;
    std::string filename = name;
    // Convert dot notation to path: "errors.404" → "errors/404"
    for (auto &c : filename)
        if (c == '.') c = '/';
    auto path = root / "resources" / "views" / (filename + ".blade.html");
    if (fs::exists(path)) {
        std::cout << "\n  " << "\033[33mWARN\033[0m" << "  View already exists: " << path.string() << "\n";
        return;
    }
    fs::create_directories(path.parent_path());
    std::ofstream out(path);
    out << "<div>\n    <!-- Content goes here -->\n</div>\n";
    std::cout << "\n  " << "\033[32mINFO\033[0m" << "  View [" << path.string() << "] created successfully.\n";
}

} // namespace caramel::console
