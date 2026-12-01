// tests/routing_cli.cpp — unit tests for route:list (RouteInfo metadata and filtering)
#include <caramel/http.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}
} // namespace

int main() {
    try {
        // --- RouteInfo fields ---
        {
            caramel::Application app;
            app.get("/users", [](const auto &) { return caramel::Response{""}; });
            app.post("/users", [](const auto &) { return caramel::Response{""}; });
            auto rs = app.routes();
            require(rs.size() == 2, "two routes registered");
            require(rs[0].method == "GET", "GET method");
            require(rs[0].path == "/users", "GET path");
            require(rs[0].middleware_count == 0, "no route middleware");
            require(rs[1].method == "POST", "POST method");
        }

        // --- Route-level middleware count reflected ---
        {
            caramel::Application app;
            using MW = caramel::Application::Middleware;
            auto pass = [](const caramel::Request &req, caramel::Application::Next next) {
                return next();
            };
            app.group("/api", [&](caramel::RouteGroup &g) {
                g.middleware(pass);
                g.get("/items", [](const auto &) { return caramel::Response{""}; });
            });
            auto rs = app.routes();
            require(rs.size() == 1, "one route in group");
            require(rs[0].path == "/api/items", "grouped path");
            require(rs[0].middleware_count == 1, "one route middleware from group");
        }

        // --- Name field default empty ---
        {
            caramel::Application app;
            app.get("/ping", [](const auto &) { return caramel::Response{""}; });
            require(app.routes()[0].name.empty(), "name empty by default");
        }

        // --- Multiple verbs and paths ---
        {
            caramel::Application app;
            app.get("/a", [](const auto &) { return caramel::Response{""}; });
            app.post("/b", [](const auto &) { return caramel::Response{""}; });
            app.put("/c", [](const auto &) { return caramel::Response{""}; });
            app.patch("/d", [](const auto &) { return caramel::Response{""}; });
            app.delete_("/e", [](const auto &) { return caramel::Response{""}; });
            auto rs = app.routes();
            require(rs.size() == 5, "five routes");
            std::vector<std::string> methods;
            for (const auto &r : rs)
                methods.push_back(r.method);
            auto has = [&](const std::string &m) {
                return std::ranges::find(methods, m) != methods.end();
            };
            require(has("GET") && has("POST") && has("PUT") && has("PATCH") && has("DELETE"),
                    "all verbs present");
        }

        std::cout << "routing_cli: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
