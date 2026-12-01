#pragma once
#include <filesystem>
#include <string>
namespace caramel::console {
void make_provider(const std::filesystem::path &root, const std::string &name);
}
