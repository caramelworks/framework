#pragma once
#include <caramel/container.hpp>
#include <caramel/service_provider.hpp>
#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <vector>

namespace caramel {

struct Request {
    std::string method;
    std::string path;
    std::string body;
    std::string remote_addr;
    // Headers stored with lowercase names for case-insensitive lookup.
    std::map<std::string, std::string, std::less<>> headers;
    // Parsed URL query parameters (?key=value).
    std::map<std::string, std::string, std::less<>> query;
    // Named route parameters (/users/:id → {"id": "42"}).
    std::map<std::string, std::string, std::less<>> params;

    std::string header(std::string_view name, std::string default_val = "") const;
    std::string query_param(std::string_view name, std::string default_val = "") const;
    std::string param(std::string_view name, std::string default_val = "") const;
    bool has_header(std::string_view name) const;
    bool has_query(std::string_view key) const;
    bool has_param(std::string_view key) const;
    std::string content_type() const;
    bool is_json() const;
    bool is_form() const;
};

struct Response {
    std::string body;
    int status = 200;
    std::string content_type = "text/plain; charset=utf-8";
    std::map<std::string, std::string> headers;

    static Response json(std::string json_body, int status = 200) {
        return Response{std::move(json_body), status, "application/json", {}};
    }
    static Response redirect(std::string url, int status = 302) {
        Response r{"", status, "text/plain", {}};
        r.headers["Location"] = std::move(url);
        return r;
    }
    static Response text(std::string body, int status = 200) {
        return Response{std::move(body), status, "text/plain; charset=utf-8", {}};
    }
};

struct RouteInfo {
    std::string method;
    std::string path;
};
class RouteGroup;
class Application {
  public:
    using Handler = std::function<Response(const Request &)>;
    using ScopedHandler = std::function<Response(const Request &, Container &)>;
    // A middleware receives the request and a `next` callable; it may call next() to continue.
    using Next = std::function<Response()>;
    using Middleware = std::function<Response(const Request &, Next)>;
    Application();
    ~Application();
    Application(const Application &) = delete;
    Application &operator=(const Application &) = delete;
    void get(std::string path, Handler handler);
    void get(std::string path, ScopedHandler handler);
    void post(std::string path, Handler handler);
    void post(std::string path, ScopedHandler handler);
    void put(std::string path, Handler handler);
    void put(std::string path, ScopedHandler handler);
    void patch(std::string path, Handler handler);
    void patch(std::string path, ScopedHandler handler);
    void delete_(std::string path, Handler handler);
    void delete_(std::string path, ScopedHandler handler);
    void group(std::string prefix, std::function<void(RouteGroup &)> callback);
    // Append a global middleware applied to every route (in registration order).
    void use(Middleware middleware);
    // Typed controller member-function registration (GET only for now).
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
    friend class RouteGroup;
    bool needs_provider(const std::type_info &type) const;
    void add_provider(const std::type_info &type, std::unique_ptr<ServiceProvider> provider);
    void add_route(std::string method, std::string path, ScopedHandler handler,
                   std::vector<Middleware> route_mw = {});
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A fluent builder returned by Application::group() for registering routes under a shared prefix.
class RouteGroup {
  public:
    using Handler = Application::Handler;
    using ScopedHandler = Application::ScopedHandler;
    using Next = Application::Next;
    using Middleware = Application::Middleware;
    void get(std::string path, Handler h);
    void get(std::string path, ScopedHandler h);
    void post(std::string path, Handler h);
    void post(std::string path, ScopedHandler h);
    void put(std::string path, Handler h);
    void put(std::string path, ScopedHandler h);
    void patch(std::string path, Handler h);
    void patch(std::string path, ScopedHandler h);
    void delete_(std::string path, Handler h);
    void delete_(std::string path, ScopedHandler h);
    void group(std::string sub_prefix, std::function<void(RouteGroup &)> callback);
    // Append a middleware applied only to routes in this group (and nested groups).
    void middleware(Middleware mw);

  private:
    friend class Application;
    RouteGroup(Application &app, std::string prefix,
               std::vector<Middleware> inherited_mw = {})
        : app_(app), prefix_(std::move(prefix)), middleware_(std::move(inherited_mw)) {}
    std::string full_path(const std::string &sub) const;
    ScopedHandler wrap_middleware(ScopedHandler h) const;
    Application &app_;
    std::string prefix_;
    std::vector<Middleware> middleware_;
};
} // namespace caramel
