#include <caramel/http.hpp>
#include <iostream>
#include <stdexcept>
int main() {
    try {
        caramel::Application app;
        app.get("/hello", [](const auto &) { return caramel::Response{"hello"}; });
        if (app.routes().size() != 1 || app.routes()[0].path != "/hello")
            return 1;
        for (auto path : {"/hello", "relative", "/regex.*"}) {
            bool rejected = false;
            try {
                app.get(path, [](const auto &) { return caramel::Response{"wrong"}; });
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            if (!rejected)
                throw std::runtime_error("Invalid or duplicate route accepted");
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
