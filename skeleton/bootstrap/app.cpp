#include <caramel/http.hpp>
#include <exception>
#include <iostream>
void register_providers(caramel::Application &app);
void register_commands(caramel::Application &app);
void web_routes(caramel::Application &app);
int main(int argc, char **argv) {
    try {
        caramel::Application app;
        register_providers(app);
        register_commands(app);
        web_routes(app);
        return app.run(argc, argv);
    } catch (const std::exception &error) {
        std::cerr << "Application error: " << error.what() << '\n';
        return 1;
    }
}
