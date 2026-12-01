#include <caramel/container.hpp>
#include <caramel/http.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace {
using Trace = std::vector<std::string>;
struct Value {
    int value;
    explicit Value(int number) : value(number) {}
};
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action) {
    try {
        action();
    } catch (const std::logic_error &) {
        return;
    }
    throw std::runtime_error("Expected bootstrap rejection");
}
struct Consumer : caramel::ServiceProvider {
    Trace &trace;
    explicit Consumer(Trace &output) : trace(output) { trace.push_back("construct consumer"); }
    void register_services(caramel::Container &) override { trace.push_back("register consumer"); }
    void boot(caramel::Application &app) override {
        require(app.services().make<Value>()->value == 42,
                "Later provider not registered before boot");
        trace.push_back("boot consumer");
        app.get("/provider", [](const auto &) { return caramel::Response{"provided"}; });
    }
};
struct Producer : caramel::ServiceProvider {
    Trace &trace;
    explicit Producer(Trace &output) : trace(output) {}
    void register_services(caramel::Container &services) override {
        trace.push_back("register producer");
        services.singleton<Value>([](auto &) { return std::make_shared<Value>(42); });
    }
    void boot(caramel::Application &) override { trace.push_back("boot producer"); }
};
struct BrokenRegister : caramel::ServiceProvider {
    void register_services(caramel::Container &) override {
        throw std::runtime_error("register failed");
    }
};
struct BrokenBoot : caramel::ServiceProvider {
    int &attempts;
    explicit BrokenBoot(int &counter) : attempts(counter) {}
    void boot(caramel::Application &) override {
        ++attempts;
        throw std::runtime_error("boot failed");
    }
};
} // namespace
int main() {
    try {
        Trace trace;
        caramel::Application app;
        app.provider<Consumer>(trace);
        app.provider<Consumer>(trace);
        app.provider<Producer>(trace);
        app.booting([&](auto &) { trace.push_back("booting"); });
        app.booted([&](auto &) { trace.push_back("booted"); });
        app.boot();
        app.boot();
        require(trace == Trace{"construct consumer", "register consumer", "register producer",
                               "booting", "boot consumer", "boot producer", "booted"},
                "Provider/hook ordering or once-only behavior");
        require(app.routes().size() == 1 && app.routes()[0].path == "/provider",
                "Provider route missing");
        bool late = false;
        app.booted([&](auto &) { late = true; });
        require(late, "Late booted hook did not execute");
        rejects([&] { app.provider<Producer>(trace); });
        rejects([&] { app.booting([](auto &) {}); });
        rejects([&] { app.get("/late", [](const auto &) { return caramel::Response{}; }); });
        try {
            app.services().bind<Value>([](auto &) { return std::make_shared<Value>(5); });
            throw std::logic_error("Container not frozen after boot");
        } catch (const caramel::ContainerError &) {
        }
        caramel::Application failed_register;
        try {
            failed_register.provider<BrokenRegister>();
            throw std::logic_error("Registration failure swallowed");
        } catch (const std::runtime_error &error) {
            require(std::string(error.what()) == "register failed", error.what());
        }
        rejects([&] { failed_register.boot(); });
        int attempts = 0;
        caramel::Application failed_boot;
        failed_boot.provider<BrokenBoot>(attempts);
        try {
            failed_boot.boot();
            throw std::logic_error("Boot failure swallowed");
        } catch (const std::runtime_error &error) {
            require(std::string(error.what()) == "boot failed", error.what());
        }
        rejects([&] { failed_boot.boot(); });
        require(attempts == 1, "Failed boot was retried");
        caramel::Application recursive;
        recursive.booting([](auto &application) { application.boot(); });
        rejects([&] { recursive.boot(); });
        rejects([&] { recursive.boot(); });
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
