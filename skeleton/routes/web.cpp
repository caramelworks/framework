#include <caramel/http.hpp>
#include <caramel/view.hpp>

void web_routes(caramel::Application &app) {
    app.get("/", [](const caramel::Request &) {
        caramel::view::Engine engine("resources/views");
        auto html = engine.render("welcome", {
            {"title", std::string("Caramel")},
            {"version", std::string("0.1.0")},
        });
        return caramel::Response{html, 200, "text/html; charset=utf-8", {}};
    });

    app.get("/api/health", [](const caramel::Request &) {
        return caramel::Response::json(R"({"status":"ok"})", 200);
    });
}
