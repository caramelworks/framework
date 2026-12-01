#include <caramel/http.hpp>
void web_routes(caramel::Application &app) {
    app.get("/", [](const caramel::Request &) { return caramel::Response{"Welcome to Caramel"}; });
}
