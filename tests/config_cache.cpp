// tests/config_cache.cpp — unit tests for Config serialization and caching
#include <caramel/config.hpp>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace {
void require(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}
namespace fs = std::filesystem;

struct TmpDir {
    fs::path path;
    TmpDir() : path(fs::temp_directory_path() / ("caramel_config_cache_test_" +
                                                   std::to_string(::getpid()))) {
        fs::create_directories(path);
    }
    ~TmpDir() { fs::remove_all(path); }
};
} // namespace

int main() {
    try {
        // --- to_json: empty config ---
        {
            caramel::Config cfg;
            require(cfg.to_json() == "{}", "empty config to_json");
        }

        // --- to_json: scalar types ---
        {
            caramel::Config cfg;
            cfg.set("name", caramel::Config::Value{"caramel"});
            cfg.set("version", caramel::Config::Value{int64_t{1}});
            cfg.set("debug", caramel::Config::Value{true});
            cfg.set("pi", caramel::Config::Value{3.14});
            cfg.set("nothing", caramel::Config::Value{nullptr});
            auto j = cfg.to_json();
            // Check key presence and basic structure.
            require(j.find("\"name\":\"caramel\"") != std::string::npos, "string in json");
            require(j.find("\"version\":1") != std::string::npos, "int in json");
            require(j.find("\"debug\":true") != std::string::npos, "bool in json");
            require(j.find("\"nothing\":null") != std::string::npos, "null in json");
        }

        // --- to_json: nested map ---
        {
            caramel::Config cfg;
            cfg.load_json(R"({"db":{"host":"localhost","port":3306}})", "");
            auto j = cfg.to_json();
            require(j.find("\"db\"") != std::string::npos, "nested key present");
            require(j.find("\"host\"") != std::string::npos, "inner key host");
        }

        // --- to_json: array ---
        {
            caramel::Config cfg;
            cfg.load_json(R"({"tags":["a","b","c"]})", "");
            auto j = cfg.to_json();
            require(j.find("\"tags\":[\"a\",\"b\",\"c\"]") != std::string::npos, "array in json");
        }

        // --- to_json: string escaping ---
        {
            caramel::Config cfg;
            cfg.set("msg", caramel::Config::Value{"say \"hello\"\nworld"});
            auto j = cfg.to_json();
            require(j.find("say \\\"hello\\\"\\nworld") != std::string::npos, "escape in json");
        }

        // --- save_cache / load_cache round-trip ---
        {
            TmpDir tmp;
            caramel::Config original;
            original.load_json(R"({"app":{"name":"Test","debug":false},"items":[1,2]})", "");
            auto cache_file = tmp.path / "config.json";
            original.save_cache(cache_file);
            require(fs::exists(cache_file), "cache file created");

            caramel::Config loaded;
            loaded.load_cache(cache_file);
            require(loaded.string("app.name") == "Test", "name round-trips");
            require(loaded.boolean("app.debug") == false, "bool round-trips");
        }

        // --- save_cache creates parent directories ---
        {
            TmpDir tmp;
            caramel::Config cfg;
            cfg.set("x", caramel::Config::Value{int64_t{42}});
            auto nested = tmp.path / "a" / "b" / "config.json";
            cfg.save_cache(nested);
            require(fs::exists(nested), "nested cache created");

            caramel::Config loaded;
            loaded.load_cache(nested);
            require(loaded.integer("x") == 42, "integer round-trips via nested path");
        }

        // --- load_cache: missing file throws ConfigError ---
        {
            caramel::Config cfg;
            bool threw = false;
            try {
                cfg.load_cache("/nonexistent/path/config.json");
            } catch (const caramel::ConfigError &) {
                threw = true;
            }
            require(threw, "missing cache file throws ConfigError");
        }

        // --- Prefix config merges correctly after serialization ---
        {
            TmpDir tmp;
            caramel::Config original;
            original.load_json(R"({"host":"localhost","port":5432})", "database");
            original.load_json(R"({"level":"debug"})", "logging");
            auto cache = tmp.path / "merged.json";
            original.save_cache(cache);

            caramel::Config loaded;
            loaded.load_cache(cache);
            require(loaded.string("database.host") == "localhost", "prefixed host");
            require(loaded.integer("database.port") == 5432, "prefixed port");
            require(loaded.string("logging.level") == "debug", "prefixed logging");
        }

        std::cout << "config_cache: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
