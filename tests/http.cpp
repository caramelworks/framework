#include <caramel/http.hpp>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
struct Controller {
    caramel::Response index(const caramel::Request &);
};
} // namespace

int main() {
    try {
        // --- Route registration and listing ---
        {
            caramel::Application app;
            app.get("/hello", [](const auto &) { return caramel::Response{"hello"}; });
            require(app.routes().size() == 1, "route count");
            require(app.routes()[0].path == "/hello", "route path");
            require(app.routes()[0].method == "GET", "route method");
        }

        // --- Null controller action rejected ---
        {
            caramel::Application app;
            bool rejected = false;
            try {
                app.get("/null",
                        static_cast<caramel::Response (Controller::*)(const caramel::Request &)>(
                            nullptr));
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            require(rejected, "null controller action not rejected");
        }

        // --- Duplicate and invalid routes rejected ---
        {
            caramel::Application app;
            app.get("/hello", [](const auto &) { return caramel::Response{""}; });
            for (auto path : {"/hello", "relative", "/regex.*"}) {
                bool rejected = false;
                try {
                    app.get(path, [](const auto &) { return caramel::Response{""}; });
                } catch (const std::invalid_argument &) {
                    rejected = true;
                }
                require(rejected, "invalid or duplicate route accepted");
            }
        }

        // --- All HTTP verbs can be registered ---
        {
            caramel::Application app;
            app.get("/r",    [](const auto &) { return caramel::Response{""}; });
            app.post("/r",   [](const auto &) { return caramel::Response{""}; });
            app.put("/r",    [](const auto &) { return caramel::Response{""}; });
            app.patch("/r",  [](const auto &) { return caramel::Response{""}; });
            app.delete_("/r",[](const auto &) { return caramel::Response{""}; });
            require(app.routes().size() == 5, "verb count");
        }

        // --- Request accessors (unit, no live server) ---
        {
            caramel::Request req;
            req.headers["content-type"] = "application/json";
            req.headers["x-custom"]     = "foo";
            req.query["page"]           = "2";

            require(req.has_header("content-type"), "has_header found");
            require(req.has_header("Content-Type"), "has_header case-insensitive");
            require(!req.has_header("missing"), "has_header absent");
            require(req.header("x-custom") == "foo", "header value");
            require(req.header("absent", "def") == "def", "header default");
            require(req.has_query("page"), "has_query found");
            require(!req.has_query("missing"), "has_query absent");
            require(req.query_param("page") == "2", "query_param value");
            require(req.query_param("missing", "1") == "1", "query_param default");
            require(req.is_json(), "is_json");
            require(!req.is_form(), "is_form false for json");
        }

        // --- is_form() ---
        {
            caramel::Request req;
            req.headers["content-type"] = "application/x-www-form-urlencoded";
            require(req.is_form(), "is_form");
            require(!req.is_json(), "is_json false for form");
        }

        // --- Route path params (unit, no live server) ---
        {
            caramel::Request req;
            req.params["id"] = "42";
            req.params["slug"] = "hello-world";
            require(req.has_param("id"), "has_param found");
            require(!req.has_param("missing"), "has_param absent");
            require(req.param("id") == "42", "param value");
            require(req.param("slug") == "hello-world", "param slug");
            require(req.param("missing", "default") == "default", "param default");
        }

        // --- Parameterised route can be registered ---
        {
            caramel::Application app;
            app.get("/users/:id", [](const auto &) { return caramel::Response{""}; });
            app.get("/users/:id/posts/:post_id", [](const auto &) { return caramel::Response{""}; });
            require(app.routes().size() == 2, "param route count");
            require(app.routes()[0].path == "/users/:id", "param route path");
        }

        // --- Response factories ---
        {
            auto j = caramel::Response::json("{\"ok\":true}", 201);
            require(j.status == 201, "json status");
            require(j.content_type == "application/json", "json content_type");
            require(j.body == "{\"ok\":true}", "json body");

            auto r = caramel::Response::redirect("/new", 301);
            require(r.status == 301, "redirect status");
            require(r.headers.count("Location") == 1, "redirect location header");
            require(r.headers.at("Location") == "/new", "redirect location value");

            auto t = caramel::Response::text("hello", 200);
            require(t.status == 200, "text status");
            require(t.body == "hello", "text body");
        }

        // --- Route groups ---
        {
            caramel::Application app;
            app.group("/api", [](caramel::RouteGroup &g) {
                g.get("/users", [](const auto &) { return caramel::Response{""}; });
                g.post("/users", [](const auto &) { return caramel::Response{""}; });
                g.group("/admin", [](caramel::RouteGroup &sub) {
                    sub.get("/stats", [](const auto &) { return caramel::Response{""}; });
                });
            });
            app.get("/health", [](const auto &) { return caramel::Response{""}; });
            require(app.routes().size() == 4, "group route count");
            auto paths = std::vector<std::string>{};
            for (const auto &r : app.routes())
                paths.push_back(r.method + " " + r.path);
            require(std::find(paths.begin(), paths.end(), "GET /api/users") != paths.end(), "group GET /api/users");
            require(std::find(paths.begin(), paths.end(), "POST /api/users") != paths.end(), "group POST /api/users");
            require(std::find(paths.begin(), paths.end(), "GET /api/admin/stats") != paths.end(), "nested group route");
            require(std::find(paths.begin(), paths.end(), "GET /health") != paths.end(), "top-level route after group");
        }

        // --- Route group null callback rejected ---
        {
            caramel::Application app;
            bool rejected = false;
            try {
                app.group("/api", std::function<void(caramel::RouteGroup &)>{});
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            require(rejected, "null group callback not rejected");
        }

        std::cout << "http: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
