#include <caramel/config.hpp>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
using caramel::Config;
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const std::string &substr) {
    try {
        action();
    } catch (const caramel::ConfigError &error) {
        if (std::string(error.what()).find(substr) == std::string::npos)
            throw std::runtime_error(std::string("Wrong error. Got: ") + error.what());
        return;
    }
    throw std::runtime_error("Expected ConfigError containing: " + substr);
}
} // namespace

int main() {
    try {
        // --- Basic set/get/has ---
        {
            Config c;
            c.set("app.name", "Caramel");
            c.set("app.debug", false);
            c.set("app.port", int64_t(8080));
            require(c.has("app.name"), "has app.name");
            require(!c.has("app.missing"), "has missing");
            require(c.string("app.name") == "Caramel", "string get");
            require(c.boolean("app.debug") == false, "bool get");
            require(c.integer("app.port") == 8080, "int get");
        }

        // --- Dot notation nesting ---
        {
            Config c;
            c.set("database.connections.sqlite.database", ":memory:");
            c.set("database.connections.sqlite.timeout", int64_t(30));
            require(c.string("database.connections.sqlite.database") == ":memory:", "nested get");
            require(c.integer("database.connections.sqlite.timeout") == 30, "nested int");
            require(!c.has("database.connections.mysql"), "absent sibling");
        }

        // --- Default values ---
        {
            Config c;
            require(c.string("missing", "default") == "default", "string default");
            require(c.integer("missing", 42) == 42, "int default");
            require(c.boolean("missing", true) == true, "bool default");
            require(c.number("missing", 3.14) > 3.0, "double default");
        }

        // --- Overwrite ---
        {
            Config c;
            c.set("x", int64_t(1));
            c.set("x", int64_t(2));
            require(c.integer("x") == 2, "overwrite");
        }

        // --- Value type conversions ---
        {
            Config c;
            c.set("v", "123");
            require(c.integer("v") == 123, "string to int");
            c.set("v", "true");
            require(c.boolean("v") == true, "string to bool");
            c.set("v", true);
            require(c.string("v") == "true", "bool to string");
            c.set("v", int64_t(7));
            require(c.string("v") == "7", "int to string");
        }

        // --- .env file parsing ---
        {
            // Write a temp .env file via a stringstream approach using load_json override
            // Test .env by writing to a temp file
            namespace fs = std::filesystem;
            auto tmp = fs::temp_directory_path() / "caramel_test.env";
            {
                std::ofstream f(tmp);
                f << "APP_NAME=Caramel\n";
                f << "APP_DEBUG=false\n";
                f << "DB_HOST=localhost\n";
                f << "# comment\n";
                f << "\n"; // blank line
                f << "SECRET=\"hello world\"\n";
                f << "SINGLE='quoted'\n";
            }
            Config c;
            c.load_env(tmp);
            fs::remove(tmp);
            require(c.string("APP_NAME") == "Caramel", "env string");
            require(c.string("APP_DEBUG") == "false", "env bool string");
            require(c.string("DB_HOST") == "localhost", "env host");
            require(c.string("SECRET") == "hello world", "env double-quoted");
            require(c.string("SINGLE") == "quoted", "env single-quoted");
            require(!c.has("# comment"), "env skips comments");
        }

        // --- JSON parsing ---
        {
            Config c;
            c.load_json(R"({
                "name": "Caramel",
                "version": 1,
                "debug": false,
                "ratio": 1.5,
                "extras": null,
                "nested": {"key": "value"},
                "tags": ["web", "api"]
            })", "app");
            require(c.string("app.name") == "Caramel", "json string");
            require(c.integer("app.version") == 1, "json int");
            require(c.boolean("app.debug") == false, "json bool");
            require(c.number("app.ratio") > 1.4, "json double");
            require(c.get("app.extras").is_null(), "json null");
            require(c.string("app.nested.key") == "value", "json nested");
            auto tags_val = c.get("app.tags");
            const auto &tags = tags_val.as_array();
            require(tags.size() == 2, "json array size");
            require(tags[0].as_string() == "web", "json array[0]");
        }

        // --- JSON file loading ---
        {
            namespace fs = std::filesystem;
            auto tmp = fs::temp_directory_path() / "database.json";
            {
                std::ofstream f(tmp);
                f << R"({"default": "sqlite", "connections": {"sqlite": {"driver": "sqlite"}}})";
            }
            Config c;
            c.load_file(tmp); // prefix = stem = "database"
            fs::remove(tmp);
            require(c.string("database.default") == "sqlite", "file load with stem prefix");
            require(c.string("database.connections.sqlite.driver") == "sqlite", "file nested");
        }

        // --- JSON parse errors ---
        {
            Config c;
            rejects([&] { c.load_json("{bad}"); }, "parse error");
            rejects([&] { c.load_json("{\"k\": }"); }, "parse error");
        }

        std::cout << "config: all tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
