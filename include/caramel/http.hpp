#pragma once
#include <caramel/container.hpp>
#include <caramel/service_provider.hpp>
#include <concepts>
#include <functional>
#include <memory>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace caramel {
struct Request {
    std::string method;
    std::string path;
    std::string body;
};
struct Response {
    std::string body;
    int status = 200;
    std::string content_type = "text/plain; charset=utf-8";
};
struct RouteInfo {
    std::string method;
    std::string path;
};
class Application {
  public:
    using Handler = std::function<Response(const Request &)>;
    using ScopedHandler = std::function<Response(const Request &, Container &)>;
    Application();
    ~Application();
    Application(const Application &) = delete;
    Application &operator=(const Application &) = delete;
    void get(std::string path, Handler handler);
    void get(std::string path, ScopedHandler handler);
    template <class Controller>
    void get(std::string path, Response (Controller::*action)(const Request &)) {
        if (!action)
            throw std::invalid_argument("Controller action must not be null");
        get(std::move(path), [action](const Request &request, Container &scope) {
            return (scope.make<Controller>().get()->*action)(request);
        });
    }
    template <class Controller>
    void get(std::string path, Response (Controller::*action)(const Request &) const) {
        if (!action)
            throw std::invalid_argument("Controller action must not be null");
        get(std::move(path), [action](const Request &request, Container &scope) {
            return (scope.make<Controller>().get()->*action)(request);
        });
    }
    Container &services();
    template <class T, class... Args>
        requires std::derived_from<T, ServiceProvider>
    void provider(Args &&...args) {
        if (needs_provider(typeid(T)))
            add_provider(typeid(T), std::make_unique<T>(std::forward<Args>(args)...));
    }
    using BootCallback = std::function<void(Application &)>;
    void booting(BootCallback callback);
    void booted(BootCallback callback);
    void boot();
    std::vector<RouteInfo> routes() const;
    int run(int argc, char **argv);

  private:
    bool needs_provider(const std::type_info &type) const;
    void add_provider(const std::type_info &type, std::unique_ptr<ServiceProvider> provider);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace caramel
