#include <caramel/http.hpp>

void web_routes(caramel::Application &app) {
    app.get("/", [](const caramel::Request &) {
        return caramel::Response::view("welcome", {
            {"title", std::string("Caramel")},
            {"version", std::string("0.1.0")},
        });
    });

    app.get("/api/health", [](const caramel::Request &) {
        return caramel::Response::json({{"status", "ok"}});
    });
}
