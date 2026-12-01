#include "generate.hpp"
#include <algorithm>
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
    std::cout << "Created app/Providers/" << name << ".hpp\n"
              << "Include it in bootstrap/providers.cpp and add app.provider<" << name << ">();\n";
}
} // namespace caramel::console
