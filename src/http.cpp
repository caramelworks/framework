#include <algorithm>
#include <atomic>
#include <caramel/container.hpp>
#include <caramel/http.hpp>
#include <charconv>
#include <chrono>
#include <csignal>
#include <httplib.h>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <typeindex>

namespace caramel {
namespace {
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> stopping{false};
void on_signal(int) { stopping.store(true, std::memory_order_relaxed); }
} // namespace
struct Application::Impl {
    enum class Phase { Configuring, Registering, Booting, Booted, Failed };
    struct Provider {
        std::type_index type;
        std::unique_ptr<ServiceProvider> instance;
    };
    Container services;
    std::vector<Provider> providers;
    std::vector<BootCallback> booting_callbacks, booted_callbacks;
    Phase phase = Phase::Configuring;
    httplib::Server server;
    std::vector<RouteInfo> routes;
    Impl() {
        services.scoped<Request>();
        server.new_task_queue = [] { return new httplib::ThreadPool(4, 4, 128); };
        server.set_read_timeout(5, 0);
        server.set_write_timeout(5, 0);
        server.set_payload_max_length(1024 * 1024);
        server.set_exception_handler([](const auto &, auto &response, auto) {
            response.status = 500;
            response.set_content("Server Error", "text/plain; charset=utf-8");
        });
        server.set_error_handler([](const auto &, auto &response) {
            if (response.body.empty())
                response.set_content("Not Found", "text/plain; charset=utf-8");
        });
    }
};
Application::Application() : impl_(std::make_unique<Impl>()) {}
Application::~Application() = default;
Container &Application::services() { return impl_->services; }
bool Application::needs_provider(const std::type_info &type) const {
    if (impl_->phase != Impl::Phase::Configuring)
        throw std::logic_error(
            "Register providers before application boot; bootstrap is not configurable");
    return std::ranges::none_of(impl_->providers, [&](const auto &provider) {
        return provider.type == std::type_index(type);
    });
}
void Application::add_provider(const std::type_info &type,
                               std::unique_ptr<ServiceProvider> provider) {
    impl_->phase = Impl::Phase::Registering;
    try {
        provider->register_services(impl_->services);
        impl_->providers.push_back({type, std::move(provider)});
        impl_->phase = Impl::Phase::Configuring;
    } catch (...) {
        impl_->phase = Impl::Phase::Failed;
        throw;
    }
}
void Application::booting(BootCallback callback) {
    if (!callback)
        throw std::invalid_argument("Empty boot callback");
    if (impl_->phase != Impl::Phase::Configuring)
        throw std::logic_error("Register booting callbacks before application boot");
    impl_->booting_callbacks.push_back(std::move(callback));
}
void Application::booted(BootCallback callback) {
    if (!callback)
        throw std::invalid_argument("Empty boot callback");
    if (impl_->phase == Impl::Phase::Booted) {
        callback(*this);
        return;
    }
    if (impl_->phase != Impl::Phase::Configuring)
        throw std::logic_error("Register booted callbacks before application boot");
    impl_->booted_callbacks.push_back(std::move(callback));
}
void Application::boot() {
    if (impl_->phase == Impl::Phase::Booted)
        return;
    if (impl_->phase != Impl::Phase::Configuring)
        throw std::logic_error(
            "Application bootstrap failed or is already running; create a new application");
    impl_->phase = Impl::Phase::Booting;
    try {
        for (const auto &callback : impl_->booting_callbacks)
            callback(*this);
        for (const auto &provider : impl_->providers)
            provider.instance->boot(*this);
        for (const auto &callback : impl_->booted_callbacks)
            callback(*this);
        impl_->services.freeze();
        impl_->phase = Impl::Phase::Booted;
        impl_->booting_callbacks.clear();
        impl_->booted_callbacks.clear();
    } catch (...) {
        impl_->phase = Impl::Phase::Failed;
        throw;
    }
}
void Application::get(std::string path, Handler handler) {
    get(std::move(path), [handler = std::move(handler)](const Request &request, Container &) {
        return handler(request);
    });
}
void Application::get(std::string path, ScopedHandler handler) {
    if (impl_->phase != Impl::Phase::Configuring && impl_->phase != Impl::Phase::Booting)
        throw std::logic_error("Register routes before application boot completes");
    if (path.empty() || path.front() != '/' ||
        path.find_first_of(".*+?()[]{}|^$\\") != std::string::npos)
        throw std::invalid_argument("GET routes currently require literal absolute paths");
    for (const auto &route : impl_->routes)
        if (route.method == "GET" && route.path == path)
            throw std::invalid_argument("Duplicate GET route: " + path);
    impl_->routes.push_back({"GET", path});
    impl_->server.Get(path, [this, handler = std::move(handler)](const auto &req, auto &res) {
        auto scope = impl_->services.scope();
        auto request = std::make_shared<Request>(Request{req.method, req.path, req.body});
        scope.instance(request);
        const auto result = handler(*request, scope);
        res.status = result.status;
        res.set_content(result.body, result.content_type);
    });
}
std::vector<RouteInfo> Application::routes() const { return impl_->routes; }
int Application::run(int argc, char **argv) {
    boot();
    std::string host = "127.0.0.1";
    std::string token;
    int port = 8000;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "route:list") {
            for (const auto &route : routes())
                std::cout << route.method << "  " << route.path << '\n';
            return 0;
        }
        if ((arg == "--host" || arg == "--port" || arg == "--ready-token") && i + 1 < argc) {
            const std::string value = argv[++i];
            if (arg == "--host")
                host = value;
            else if (arg == "--ready-token")
                token = value;
            else {
                auto [end, error] =
                    std::from_chars(value.data(), value.data() + value.size(), port);
                if (error != std::errc{} || end != value.data() + value.size() || port < 1 ||
                    port > 65535)
                    throw std::invalid_argument("Invalid port");
            }
        } else
            throw std::invalid_argument("Unknown worker argument: " + arg);
    }
    impl_->services.freeze();
    if (!token.empty())
        impl_->server.Get("/__caramel/ready", [token](const auto &, auto &res) {
            res.set_content(token, "text/plain");
        });
    if (!impl_->server.bind_to_port(host, port)) {
        std::cerr << "Cannot bind " << host << ':' << port
                  << "; check host and port availability.\n";
        return 1;
    }
    stopping = 0;
    auto old_int = std::signal(SIGINT, on_signal);
    auto old_term = std::signal(SIGTERM, on_signal);
    std::jthread shutdown([&](std::stop_token stop) {
        while (!stop.stop_requested() && !stopping)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (stopping)
            impl_->server.stop();
    });
    const bool success = impl_->server.listen_after_bind();
    shutdown.request_stop();
    shutdown.join();
    std::signal(SIGINT, old_int);
    std::signal(SIGTERM, old_term);
    return success ? 0 : 1;
}
} // namespace caramel

// Internal development-supervisor probe; vendor transport stays out of app headers.
namespace caramel::console {
bool ready(const std::string &host, int port, const std::string &token) {
    httplib::Client client(host, port);
    client.set_connection_timeout(0, 100000);
    client.set_read_timeout(0, 100000);
    client.set_write_timeout(0, 100000);
    auto response = client.Get("/__caramel/ready");
    return response && response->status == 200 && response->body == token;
}
} // namespace caramel::console
