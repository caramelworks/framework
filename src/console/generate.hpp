#pragma once
#include <filesystem>
#include <string>
namespace caramel::console {
void make_provider(const std::filesystem::path &root, const std::string &name);
void make_command(const std::filesystem::path &root, const std::string &name);
void make_controller(const std::filesystem::path &root, const std::string &name);
void make_model(const std::filesystem::path &root, const std::string &name, bool migration);
void make_middleware(const std::filesystem::path &root, const std::string &name);
void make_test(const std::filesystem::path &root, const std::string &name);
void make_job(const std::filesystem::path &root, const std::string &name);
void make_migration(const std::filesystem::path &root, const std::string &name);
void make_policy(const std::filesystem::path &root, const std::string &name);
void make_seeder(const std::filesystem::path &root, const std::string &name);
} // namespace caramel::console
