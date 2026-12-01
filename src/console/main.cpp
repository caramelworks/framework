#include <CLI/CLI.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <uv.h>

namespace fs = std::filesystem;
namespace {
fs::path executable_prefix() {
    char buffer[8192];
    size_t size = sizeof(buffer);
    if (uv_exepath(buffer, &size) != 0)
        throw std::runtime_error("Cannot locate caramel executable");
    return fs::path(std::string(buffer, size)).parent_path().parent_path();
}
void create_app(const fs::path &destination) {
    if (fs::exists(destination))
        throw std::runtime_error("Destination already exists: " + destination.string());
    const auto prefix = executable_prefix();
    auto skeleton = prefix / "share/caramel/skeleton";
    auto package = prefix / "lib/cmake/Caramel";
    if (!fs::exists(skeleton))
        skeleton = CARAMEL_SOURCE_SKELETON;
    if (!fs::exists(package / "CaramelConfig.cmake"))
        package = CARAMEL_BUILD_PACKAGE_DIR;
    fs::create_directories(destination.parent_path());
    if (!fs::create_directory(destination))
        throw std::runtime_error("Cannot create destination");
    try {
        fs::copy(skeleton, destination, fs::copy_options::recursive);
        const auto cmake = destination / "CMakeLists.txt";
        std::ifstream input(cmake);
        std::string contents{std::istreambuf_iterator<char>(input), {}};
        const std::string marker = "@CARAMEL_PACKAGE_DIR@";
        auto pos = contents.find(marker);
        if (pos == std::string::npos)
            throw std::runtime_error("Invalid application skeleton");
        // Bracket arguments prevent CMake interpreting spaces, dollars or semicolons in paths.
        const auto value = package.generic_string();
        if (value.find("]=]") != std::string::npos)
            throw std::runtime_error("Unsupported framework path");
        contents.replace(pos - 1, marker.size() + 2, "[=[" + value + "]=]");
        std::ofstream output(cmake);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output << contents;
    } catch (...) {
        fs::remove_all(destination); // Only the directory created exclusively above.
        throw;
    }
    std::cout << "Application created at " << destination.string() << '\n';
}
} // namespace
int main(int argc, char **argv) {
    CLI::App cli{"Caramel — independent native C++ web framework"};
    cli.set_version_flag("--version", "Caramel 0.1.0");
    cli.require_subcommand(1);
    std::string destination;
    auto *create = cli.add_subcommand("new", "Create an application");
    create->add_option("path", destination)->required();
    try {
        cli.parse(argc, argv);
        if (*create)
            create_app(fs::absolute(destination));
        return 0;
    } catch (const CLI::ParseError &error) {
        return cli.exit(error);
    } catch (const std::exception &error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
