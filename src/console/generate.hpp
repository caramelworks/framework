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
void make_event(const std::filesystem::path &root, const std::string &name);
void make_listener(const std::filesystem::path &root, const std::string &name);
void make_mail(const std::filesystem::path &root, const std::string &name);
void make_notification(const std::filesystem::path &root, const std::string &name);
void make_rule(const std::filesystem::path &root, const std::string &name);
void make_exception(const std::filesystem::path &root, const std::string &name);
void make_channel(const std::filesystem::path &root, const std::string &name);
void make_factory(const std::filesystem::path &root, const std::string &name);
void make_request(const std::filesystem::path &root, const std::string &name);
void make_resource(const std::filesystem::path &root, const std::string &name);
void make_observer(const std::filesystem::path &root, const std::string &name);
void make_scope(const std::filesystem::path &root, const std::string &name);
void make_cast(const std::filesystem::path &root, const std::string &name);
void make_class(const std::filesystem::path &root, const std::string &name);
void make_enum(const std::filesystem::path &root, const std::string &name);
void make_interface(const std::filesystem::path &root, const std::string &name);
void make_view(const std::filesystem::path &root, const std::string &name);
} // namespace caramel::console
