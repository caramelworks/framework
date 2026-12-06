#include <algorithm>
#include <atomic>
#include <caramel/config.hpp>
#include <caramel/container.hpp>
#include <caramel/database/connection.hpp>
#include <caramel/database/row.hpp>
#include <caramel/cache/cache.hpp>
#include <caramel/http.hpp>
#include <caramel/http/async_server.hpp>
#include <caramel/support/json.hpp>
#include <caramel/support/terminal.hpp>
#include "http_internal.hpp"
#include <charconv>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <httplib.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <typeindex>

namespace caramel {

// ---- Shared utilities (also used by async_server.cpp) ----------------------

namespace internal {

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}
} // namespace internal

// ---- Request accessors -----------------------------------------------------
static std::string lower(std::string s) { return internal::lower(std::move(s)); }
std::string Request::header(std::string_view name, std::string default_val) const {
    auto it = headers.find(name);
    if (it != headers.end())
        return it->second;
    // Try lowercase fallback
    auto it2 = headers.find(lower(std::string(name)));
    return it2 != headers.end() ? it2->second : default_val;
}
std::string Request::query_param(std::string_view name, std::string default_val) const {
    auto it = query.find(name);
    return it != query.end() ? it->second : default_val;
}
bool Request::has_header(std::string_view name) const {
    return headers.contains(name) || headers.contains(lower(std::string(name)));
}
bool Request::has_query(std::string_view key) const { return query.contains(key); }
std::string Request::param(std::string_view name, std::string default_val) const {
    auto it = params.find(name);
    return it != params.end() ? it->second : default_val;
}
bool Request::has_param(std::string_view key) const { return params.contains(key); }
std::string Request::content_type() const { return header("content-type"); }
bool Request::is_json() const {
    return content_type().find("application/json") != std::string::npos;
}
bool Request::is_form() const {
    return content_type().find("application/x-www-form-urlencoded") != std::string::npos;
}

// Percent-decode a URL-encoded string.
namespace internal {
std::string url_decode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out += ' ';
        } else if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], '\0'};
            char *end;
            long val = std::strtol(hex, &end, 16);
            if (end == hex + 2) { out += static_cast<char>(val); i += 2; }
            else out += s[i];
        } else {
            out += s[i];
        }
    }
    return out;
}

// Parse application/x-www-form-urlencoded body into a map.
std::map<std::string, std::string, std::less<>> parse_form(std::string_view body) {
    std::map<std::string, std::string, std::less<>> result;
    std::size_t pos = 0;
    while (pos < body.size()) {
        std::size_t amp = body.find('&', pos);
        if (amp == std::string_view::npos) amp = body.size();
        std::string_view pair = body.substr(pos, amp - pos);
        std::size_t eq = pair.find('=');
        if (eq != std::string_view::npos) {
            result[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
        } else if (!pair.empty()) {
            result[url_decode(pair)] = "";
        }
        pos = amp + 1;
    }
    return result;
}

// Match a route pattern with :param segments against a request path.
bool match_route(const std::string &pattern, const std::string &path,
                 std::map<std::string, std::string, std::less<>> &params) {
    params.clear();
    // Split by '/'.
    auto split = [](const std::string &s) {
        std::vector<std::string> parts;
        std::size_t pos = 0;
        while (pos < s.size()) {
            if (s[pos] == '/') { ++pos; continue; }
            auto next = s.find('/', pos);
            if (next == std::string::npos) next = s.size();
            parts.push_back(s.substr(pos, next - pos));
            pos = next;
        }
        return parts;
    };
    auto pattern_parts = split(pattern);
    auto path_parts = split(path);
    if (pattern_parts.size() != path_parts.size()) return false;
    for (std::size_t i = 0; i < pattern_parts.size(); ++i) {
        if (!pattern_parts[i].empty() && pattern_parts[i][0] == ':') {
            params[pattern_parts[i].substr(1)] = url_decode(path_parts[i]);
        } else if (pattern_parts[i] != path_parts[i]) {
            return false;
        }
    }
    return true;
}

} // namespace internal
static std::string url_decode(std::string_view s) { return internal::url_decode(s); }
static std::map<std::string, std::string, std::less<>> parse_form(std::string_view body) { return internal::parse_form(body); }

// Parse JSON object body into string map (top-level string/number/bool values).
static std::map<std::string, std::string, std::less<>> parse_json_input(std::string_view body) {
    std::map<std::string, std::string, std::less<>> result;
    try {
        auto val = caramel::json::parse(std::string(body));
        if (!val.is_object()) return result;
        for (const auto &[k, v] : val.as_object()) {
            if (v.is_string()) result[k] = v.as_string();
            else if (v.is_number()) {
                double d = v.as_number();
                if (d == static_cast<double>(static_cast<long long>(d)))
                    result[k] = std::to_string(static_cast<long long>(d));
                else result[k] = std::to_string(d);
            } else if (v.is_bool()) {
                result[k] = v.as_bool() ? "true" : "false";
            } else if (v.is_null()) {
                result[k] = "";
            }
        }
    } catch (...) {}
    return result;
}

std::map<std::string, std::string, std::less<>> Request::all_input() const {
    if (is_json()) return parse_json_input(body);
    if (is_form()) return parse_form(body);
    return {};
}

std::optional<std::string> Request::input_opt(std::string_view key) const {
    auto map = all_input();
    auto it = map.find(key);
    if (it != map.end()) return it->second;
    return std::nullopt;
}

std::string Request::input(std::string_view key, std::string default_val) const {
    return input_opt(key).value_or(std::move(default_val));
}

bool Request::filled(std::string_view key) const {
    auto v = input_opt(key);
    return v.has_value() && !v->empty();
}
void Request::merge(const std::map<std::string, std::string> &values) {
    // Merge into the body as form-encoded data
    for (const auto &[k, v] : values) {
        if (!body.empty()) body += '&';
        body += k + "=" + v;
    }
}
void Request::mergeIfMissing(const std::map<std::string, std::string> &values) {
    auto existing = all_input();
    for (const auto &[k, v] : values) {
        if (existing.find(k) == existing.end()) {
            if (!body.empty()) body += '&';
            body += k + "=" + v;
        }
    }
}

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
    std::vector<Provider> deferred_providers; // registered at end of boot()
    std::vector<BootCallback> booting_callbacks, booted_callbacks;
    std::string config_path = "config";
    std::string optimize_path = "bootstrap/cache";
    Phase phase = Phase::Configuring;
    httplib::Server server;
    std::vector<RouteInfo> routes;
    std::unordered_map<std::string, std::string> named_routes; // name → path
    std::vector<Application::Middleware> global_middleware;
    std::unordered_map<std::string, std::vector<Application::Middleware>> middleware_groups;
    std::vector<std::unique_ptr<console::Command>> commands;
    std::vector<AsyncRouteEntry> route_entries; // backend-agnostic route storage
    std::string base_url_; // for signed URL generation
    std::string app_key_;  // for HMAC signing
    std::string public_dir_ = "public";  // static file directory
    std::string public_mount_ = "/";     // URL mount point
    bool public_path_set_ = false;       // true if user called public_path()
    Application::Handler fallback_handler_;
    Impl() {
        services.scoped<Request>();
        auto hw = std::thread::hardware_concurrency();
        int workers = hw > 0 ? static_cast<int>(hw) : 8;
        server.new_task_queue = [workers] { return new httplib::ThreadPool(workers, workers, 2048); };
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
    const std::type_index key(type);
    return std::ranges::none_of(impl_->providers, [&](const auto &p) { return p.type == key; }) &&
           std::ranges::none_of(impl_->deferred_providers, [&](const auto &p) { return p.type == key; });
}
void Application::add_provider(const std::type_info &type,
                               std::unique_ptr<ServiceProvider> provider) {
    impl_->phase = Impl::Phase::Registering;
    try {
        if (provider->is_deferred()) {
            // Deferred providers: skip register_services() now; called at end of boot().
            impl_->deferred_providers.push_back({type, std::move(provider)});
        } else {
            provider->register_services(impl_->services);
            impl_->providers.push_back({type, std::move(provider)});
        }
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
        // Non-deferred providers: boot() after all were registered eagerly.
        for (const auto &provider : impl_->providers)
            provider.instance->boot(*this);
        // Deferred providers: register_services() then boot() at end of boot sequence.
        for (auto &provider : impl_->deferred_providers) {
            provider.instance->register_services(impl_->services);
            provider.instance->boot(*this);
            // Move to main providers list so deferred_providers() reports correctly.
            impl_->providers.push_back({provider.type, std::move(provider.instance)});
        }
        impl_->deferred_providers.clear();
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
static void apply_response(const Response &result, httplib::Response &res) {
    res.status = result.status;
    for (const auto &[name, value] : result.headers) {
        // with_cookie() stores cookies as "Set-Cookie:N" to allow multiple
        // cookies in a single-key map; strip the suffix before sending.
        const auto colon = name.find(':');
        const std::string real_name =
            (colon != std::string::npos && name.substr(0, colon) == "Set-Cookie")
                ? "Set-Cookie"
                : name;
        res.set_header(real_name.c_str(), value.c_str());
    }
    res.set_content(result.body, result.content_type);
}
static std::shared_ptr<Request> build_request(const httplib::Request &req) {
    auto request = std::make_shared<Request>();
    request->method = req.method;
    request->path = req.path;
    request->body = req.body;
    request->remote_addr = req.remote_addr;
    for (const auto &[name, value] : req.headers)
        request->headers[lower(name)] = value;
    for (const auto &[key, value] : req.params)
        request->query[key] = value;
    for (const auto &[key, value] : req.path_params)
        request->params[key] = value;
    return request;
}
// Run a combined middleware stack then call the handler.
// global_mw is read at dispatch time (dynamic), route_mw is captured at registration time.
namespace internal {
Response run_pipeline(const std::vector<Application::Middleware> &global_mw,
                      const std::vector<Application::Middleware> &route_mw,
                      const Application::ScopedHandler &handler,
                      const Request &req, Container &scope) {
    std::function<Response(std::size_t, bool)> run = [&](std::size_t i, bool in_route) -> Response {
        if (!in_route) {
            if (i < global_mw.size())
                return global_mw[i](req, [&]() { return run(i + 1, false); });
            // Transition to route_mw
            return run(0, true);
        }
        if (i < route_mw.size())
            return route_mw[i](req, [&]() { return run(i + 1, true); });
        return handler(req, scope);
    };
    return run(0, false);
}
} // namespace internal
static Response run_pipeline(const std::vector<Application::Middleware> &global_mw,
                              const std::vector<Application::Middleware> &route_mw,
                              const Application::ScopedHandler &handler,
                              const Request &req, Container &scope) {
    return internal::run_pipeline(global_mw, route_mw, handler, req, scope);
}
void Application::add_route(std::string method, std::string path, ScopedHandler handler,
                             std::vector<Middleware> route_mw, int extra_mw_count,
                             std::string route_name) {
    if (impl_->phase != Impl::Phase::Configuring && impl_->phase != Impl::Phase::Booting)
        throw std::logic_error("Register routes before application boot completes");
    if (path.empty() || path.front() != '/' ||
        path.find_first_of(".*+?()[]{}|^$\\") != std::string::npos)
        throw std::invalid_argument(method + " route path must be an absolute path (optionally with :param segments)");
    for (const auto &route : impl_->routes)
        if (route.method == method && route.path == path)
            throw std::invalid_argument("Duplicate " + method + " route: " + path);
    impl_->routes.push_back({method, path, route_name, static_cast<int>(route_mw.size()) + extra_mw_count});
    if (!route_name.empty())
        impl_->named_routes[route_name] = path;
    // Store for async backend (before handler/mw are moved).
    impl_->route_entries.push_back({method, path, handler, route_mw});
    auto dispatch = [this, h = std::move(handler),
                     rmw = std::move(route_mw)](const httplib::Request &req,
                                                httplib::Response &res) {
        auto scope = impl_->services.scope();
        auto request = build_request(req);
        scope.instance(request);
        try {
            apply_response(run_pipeline(impl_->global_middleware, rmw, h, *request, scope), res);
        } catch (const HttpException &e) {
            res.status = e.status();
            res.set_content(e.what(), "text/plain; charset=utf-8");
        }
    };
    if (method == "GET")
        impl_->server.Get(path, dispatch);
    else if (method == "POST")
        impl_->server.Post(path, dispatch);
    else if (method == "PUT")
        impl_->server.Put(path, dispatch);
    else if (method == "PATCH")
        impl_->server.Patch(path, dispatch);
    else if (method == "DELETE")
        impl_->server.Delete(path, dispatch);
}
static Application::ScopedHandler wrap(Application::Handler handler) {
    return [h = std::move(handler)](const Request &req, Container &) { return h(req); };
}
// ---- RouteGroup -----------------------------------------------------------
std::string RouteGroup::full_path(const std::string &sub) const {
    // Strip trailing slash from prefix; ensure sub starts with /.
    std::string p = prefix_;
    while (!p.empty() && p.back() == '/')
        p.pop_back();
    if (!sub.empty() && sub.front() != '/')
        p += '/';
    p += sub;
    return p;
}
void RouteGroup::middleware(Middleware mw) {
    if (!mw)
        throw std::invalid_argument("Middleware must not be null");
    middleware_.push_back(std::move(mw));
}
RouteGroup::ScopedHandler RouteGroup::wrap_middleware(ScopedHandler h) const {
    // Per-route middleware only; global is applied in add_route.
    if (middleware_.empty())
        return h;
    return [mw = middleware_, h = std::move(h)](const Request &req, Container &scope) -> Response {
        std::function<Response(std::size_t)> run = [&](std::size_t i) -> Response {
            if (i >= mw.size())
                return h(req, scope);
            return mw[i](req, [&]() { return run(i + 1); });
        };
        return run(0);
    };
}
void RouteGroup::get(std::string path, Handler h) {
    app_.add_route("GET", full_path(path), wrap_middleware(wrap(std::move(h))), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::get(std::string path, ScopedHandler h) {
    app_.add_route("GET", full_path(path), wrap_middleware(std::move(h)), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::post(std::string path, Handler h) {
    app_.add_route("POST", full_path(path), wrap_middleware(wrap(std::move(h))), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::post(std::string path, ScopedHandler h) {
    app_.add_route("POST", full_path(path), wrap_middleware(std::move(h)), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::put(std::string path, Handler h) {
    app_.add_route("PUT", full_path(path), wrap_middleware(wrap(std::move(h))), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::put(std::string path, ScopedHandler h) {
    app_.add_route("PUT", full_path(path), wrap_middleware(std::move(h)), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::patch(std::string path, Handler h) {
    app_.add_route("PATCH", full_path(path), wrap_middleware(wrap(std::move(h))), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::patch(std::string path, ScopedHandler h) {
    app_.add_route("PATCH", full_path(path), wrap_middleware(std::move(h)), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::delete_(std::string path, Handler h) {
    app_.add_route("DELETE", full_path(path), wrap_middleware(wrap(std::move(h))), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::delete_(std::string path, ScopedHandler h) {
    app_.add_route("DELETE", full_path(path), wrap_middleware(std::move(h)), {}, static_cast<int>(middleware_.size()));
}
void RouteGroup::group(std::string sub_prefix, std::function<void(RouteGroup &)> callback) {
    if (!callback)
        throw std::invalid_argument("Route group callback must not be null");
    RouteGroup nested(app_, full_path(sub_prefix), middleware_);
    callback(nested);
}
void Application::group(std::string prefix, std::function<void(RouteGroup &)> callback) {
    if (!callback)
        throw std::invalid_argument("Route group callback must not be null");
    RouteGroup grp(*this, std::move(prefix));
    callback(grp);
}
void Application::use(Middleware middleware) {
    if (!middleware)
        throw std::invalid_argument("Global middleware must not be null");
    impl_->global_middleware.push_back(std::move(middleware));
}
void Application::fallback(Handler handler) {
    impl_->fallback_handler_ = std::move(handler);
    // Re-set error handler to use fallback
    impl_->server.set_error_handler([this](const auto &req, auto &response) {
        if (response.status == 404 && impl_->fallback_handler_) {
            Request cr;
            cr.method = req.method;
            cr.path = req.path;
            auto r = impl_->fallback_handler_(cr);
            response.status = r.status;
            response.set_content(r.body, r.content_type);
            for (const auto &[k, v] : r.headers)
                response.set_header(k, v);
        } else if (response.body.empty()) {
            response.set_content("Not Found", "text/plain; charset=utf-8");
        }
    });
}
void Application::middleware_group(std::string name, std::vector<Middleware> middlewares) {
    impl_->middleware_groups[std::move(name)] = std::move(middlewares);
}
void Application::group(std::string group_name, std::string prefix,
                        std::function<void(RouteGroup &)> callback) {
    if (!callback)
        throw std::invalid_argument("Route group callback must not be null");
    auto it = impl_->middleware_groups.find(group_name);
    std::vector<Middleware> inherited;
    if (it != impl_->middleware_groups.end())
        inherited = it->second;
    RouteGroup grp(*this, std::move(prefix), std::move(inherited));
    callback(grp);
}
// ---------------------------------------------------------------------------
void Application::get(std::string path, Handler h) { add_route("GET", std::move(path), wrap(std::move(h))); }
void Application::get(std::string path, ScopedHandler h) { add_route("GET", std::move(path), std::move(h)); }
void Application::post(std::string path, Handler h) { add_route("POST", std::move(path), wrap(std::move(h))); }
void Application::post(std::string path, ScopedHandler h) { add_route("POST", std::move(path), std::move(h)); }
void Application::put(std::string path, Handler h) { add_route("PUT", std::move(path), wrap(std::move(h))); }
void Application::put(std::string path, ScopedHandler h) { add_route("PUT", std::move(path), std::move(h)); }
void Application::patch(std::string path, Handler h) { add_route("PATCH", std::move(path), wrap(std::move(h))); }
void Application::patch(std::string path, ScopedHandler h) { add_route("PATCH", std::move(path), std::move(h)); }
void Application::delete_(std::string path, Handler h) { add_route("DELETE", std::move(path), wrap(std::move(h))); }
void Application::delete_(std::string path, ScopedHandler h) { add_route("DELETE", std::move(path), std::move(h)); }
std::vector<RouteInfo> Application::routes() const { return impl_->routes; }

void Application::route_name(std::string name, std::string method, std::string path,
                              Handler h) {
    add_route(std::move(method), std::move(path), wrap(std::move(h)), {}, 0, std::move(name));
}
void Application::route_name(std::string name, std::string method, std::string path,
                              ScopedHandler h) {
    add_route(std::move(method), std::move(path), std::move(h), {}, 0, std::move(name));
}

std::string Application::url(const std::string &name,
                              const std::map<std::string, std::string> &params) const {
    const auto it = impl_->named_routes.find(name);
    if (it == impl_->named_routes.end())
        throw std::invalid_argument("No route named \"" + name + "\"");
    std::string path = it->second;
    // Substitute :param placeholders.
    for (const auto &[key, val] : params) {
        const std::string placeholder = ":" + key;
        const auto pos = path.find(placeholder);
        if (pos != std::string::npos)
            path.replace(pos, placeholder.size(), val);
    }
    return path;
}

void Application::set_base_url(std::string base_url) {
    impl_->base_url_ = std::move(base_url);
}
void Application::set_key(std::string key) {
    impl_->app_key_ = std::move(key);
}

static std::string get_app_key_or_default(const std::string &stored) {
    if (!stored.empty()) return stored;
    const char *env = std::getenv("APP_KEY");
    return env ? std::string(env) : "caramel-default-key";
}

static std::string get_base_url_or_default(const std::string &stored) {
    if (!stored.empty()) return stored;
    const char *env = std::getenv("APP_URL");
    return env ? std::string(env) : "http://localhost";
}

std::string Application::signed_route(const std::string &name,
                                       const std::map<std::string, std::string> &params) const {
    std::string path = url(name, params);
    std::string full = get_base_url_or_default(impl_->base_url_) + path;
    return SignedUrl::create(full, get_app_key_or_default(impl_->app_key_));
}

std::string Application::temporary_signed_route(
    const std::string &name, std::chrono::seconds ttl,
    const std::map<std::string, std::string> &params) const {
    std::string path = url(name, params);
    std::string full = get_base_url_or_default(impl_->base_url_) + path;
    return SignedUrl::create_temporary(full, ttl, get_app_key_or_default(impl_->app_key_));
}

bool Application::has_valid_signature(const std::string &full_url) const {
    return SignedUrl::verify(full_url, get_app_key_or_default(impl_->app_key_));
}

void Application::add_command(std::unique_ptr<console::Command> cmd) {
    impl_->commands.push_back(std::move(cmd));
}
void Application::config_path(std::string path) { impl_->config_path = std::move(path); }
void Application::optimize_path(std::string path) { impl_->optimize_path = std::move(path); }
void Application::public_path(std::string dir, std::string mount) {
    impl_->public_dir_ = std::move(dir);
    impl_->public_mount_ = std::move(mount);
    impl_->public_path_set_ = true;
}
int Application::run(int argc, char **argv) {
    boot();
    // --- Console command dispatch -------------------------------------------
    // If the first argument matches a registered command name, execute it and
    // return without starting the HTTP server.
    if (argc > 1) {
        std::string_view cmd_name = argv[1];
        if (cmd_name == "route:list") {
            // Parse --method and --path filter options.
            std::string filter_method, filter_path;
            for (int i = 2; i < argc; ++i) {
                std::string_view a = argv[i];
                if ((a == "--method" || a == "-m") && i + 1 < argc)
                    filter_method = argv[++i];
                else if ((a == "--path" || a == "-p") && i + 1 < argc)
                    filter_path = argv[++i];
            }
            // Collect matching routes.
            auto all = routes();
            std::vector<RouteInfo> visible;
            for (const auto &r : all) {
                if (!filter_method.empty()) {
                    std::string fm = filter_method;
                    std::ranges::transform(fm, fm.begin(), [](unsigned char c) {
                        return static_cast<char>(std::toupper(c));
                    });
                    if (r.method != fm)
                        continue;
                }
                if (!filter_path.empty() && r.path.find(filter_path) == std::string::npos)
                    continue;
                visible.push_back(r);
            }
            if (visible.empty()) {
                std::cout << '\n' << term::bg_yellow("  WARN  ") << " No routes found.\n";
                return 0;
            }
            std::cout << '\n';
            auto color_method = [](const std::string &m) -> std::string {
                if (m == "GET")    return term::green(m);
                if (m == "POST")   return term::yellow(m);
                if (m == "PUT" || m == "PATCH") return term::cyan(m);
                if (m == "DELETE") return term::red(m);
                return m;
            };
            // Auto-size columns: Method | Path | Middleware
            std::size_t w_method = 6, w_path = 4, w_mw = 10;
            for (const auto &r : visible) {
                w_method = std::max(w_method, r.method.size());
                w_path   = std::max(w_path,   r.path.size());
            }
            auto hline = [&]() {
                std::cout << "  +" << std::string(w_method + 2, '-') << '+'
                          << std::string(w_path + 2, '-') << '+'
                          << std::string(w_mw + 2, '-') << "+\n";
            };
            auto row = [&](const std::string &m, std::string_view p, std::string_view mw, bool is_header = false) {
                // For colored method, we need to pad the visible width
                std::string method_str = is_header ? std::string(m) : color_method(m);
                int pad = static_cast<int>(w_method) - static_cast<int>(m.size());
                std::string padding(pad > 0 ? pad : 0, ' ');
                std::cout << "  | " << method_str << padding
                          << " | " << std::left << std::setw(static_cast<int>(w_path)) << p
                          << " | " << std::setw(static_cast<int>(w_mw)) << mw << " |\n";
            };
            hline();
            row("Method", "Path", "Middleware", true);
            hline();
            for (const auto &r : visible)
                row(r.method, r.path, std::to_string(r.middleware_count));
            hline();
            std::cout << "\n  " << term::dim(std::to_string(visible.size()) + " route(s)") << '\n';
            return 0;
        }
        // ---- config:cache ----
        if (cmd_name == "config:cache") {
            namespace fs = std::filesystem;
            Config cfg;
            const fs::path cfg_dir(impl_->config_path);
            if (fs::exists(cfg_dir) && fs::is_directory(cfg_dir)) {
                for (const auto &entry : fs::directory_iterator(cfg_dir)) {
                    if (entry.is_regular_file() && entry.path().extension() == ".json")
                        cfg.load_file(entry.path());
                }
            }
            const fs::path cache_file = fs::path(impl_->optimize_path) / "config.json";
            cfg.save_cache(cache_file);
            std::cout << '\n' << term::bg_green("  INFO  ") << " Configuration cached to " << cache_file.string() << '\n';
            return 0;
        }
        // ---- config:clear ----
        if (cmd_name == "config:clear") {
            namespace fs = std::filesystem;
            const fs::path cache_file = fs::path(impl_->optimize_path) / "config.json";
            if (fs::exists(cache_file)) {
                fs::remove(cache_file);
                std::cout << '\n' << term::bg_green("  INFO  ") << " Configuration cache cleared.\n";
            } else {
                std::cout << '\n' << term::bg_yellow("  WARN  ") << " No configuration cache found.\n";
            }
            return 0;
        }
        // ---- optimize ----
        if (cmd_name == "optimize") {
            // Run all caching operations.
            namespace fs = std::filesystem;
            Config cfg;
            const fs::path cfg_dir(impl_->config_path);
            if (fs::exists(cfg_dir) && fs::is_directory(cfg_dir)) {
                for (const auto &entry : fs::directory_iterator(cfg_dir)) {
                    if (entry.is_regular_file() && entry.path().extension() == ".json")
                        cfg.load_file(entry.path());
                }
            }
            const fs::path cache_file = fs::path(impl_->optimize_path) / "config.json";
            cfg.save_cache(cache_file);
            std::cout << '\n' << term::bg_green("  INFO  ") << " Caching configuration.\n";
            std::cout << term::bg_green("  INFO  ") << " Configuration cached successfully.\n";
            // Also cache views.
            const fs::path views_dir("resources/views");
            if (fs::exists(views_dir)) {
                const fs::path view_cache = fs::path(impl_->optimize_path) / "views";
                fs::create_directories(view_cache);
                for (const auto &entry : fs::recursive_directory_iterator(views_dir)) {
                    if (!entry.is_regular_file()) continue;
                    auto rel = fs::relative(entry.path(), views_dir);
                    auto dest = view_cache / rel;
                    fs::create_directories(dest.parent_path());
                    fs::copy_file(entry.path(), dest, fs::copy_options::overwrite_existing);
                }
                std::cout << term::bg_green("  INFO  ") << " Views cached.\n";
            }
            return 0;
        }
        // ---- optimize:clear ----
        if (cmd_name == "optimize:clear") {
            namespace fs = std::filesystem;
            const fs::path cache_dir(impl_->optimize_path);
            bool any = false;
            for (const char *name : {"config.json"}) {
                auto p = cache_dir / name;
                if (fs::exists(p)) { fs::remove(p); any = true; }
            }
            auto view_cache = cache_dir / "views";
            if (fs::exists(view_cache)) { fs::remove_all(view_cache); any = true; }
            std::cout << '\n' << (any ? term::bg_green("  INFO  ") + " Optimization caches cleared.\n"
                                     : term::bg_yellow("  WARN  ") + " No optimization caches found.\n");
            return 0;
        }
        // ---- view:cache ----
        if (cmd_name == "view:cache") {
            namespace fs = std::filesystem;
            const fs::path views_dir("resources/views");
            const fs::path cache_dir = fs::path(impl_->optimize_path) / "views";
            if (!fs::exists(views_dir)) {
                std::cout << '\n' << term::bg_yellow("  WARN  ") << " No views directory found at " << views_dir << '\n';
                return 0;
            }
            fs::create_directories(cache_dir);
            int count = 0;
            for (const auto &entry : fs::recursive_directory_iterator(views_dir)) {
                if (!entry.is_regular_file()) continue;
                auto rel = fs::relative(entry.path(), views_dir);
                auto dest = cache_dir / rel;
                fs::create_directories(dest.parent_path());
                fs::copy_file(entry.path(), dest, fs::copy_options::overwrite_existing);
                ++count;
            }
            std::cout << '\n' << term::bg_green("  INFO  ") << ' ' << count << " view(s) cached to " << cache_dir.string() << '\n';
            return 0;
        }
        // ---- view:clear ----
        if (cmd_name == "view:clear") {
            namespace fs = std::filesystem;
            const fs::path cache_dir = fs::path(impl_->optimize_path) / "views";
            if (fs::exists(cache_dir)) {
                fs::remove_all(cache_dir);
                std::cout << '\n' << term::bg_green("  INFO  ") << " View cache cleared.\n";
            } else {
                std::cout << '\n' << term::bg_yellow("  WARN  ") << " No view cache found.\n";
            }
            return 0;
        }
        for (auto &cmd : impl_->commands) {
            if (cmd->name() == cmd_name) {
                // Set up the command's argument/option spec.
                console::CommandDef def;
                cmd->setup(def);
                // Parse remaining argv.
                try {
                    def.parse(argc, argv, 2);
                } catch (const std::invalid_argument &e) {
                    std::cerr << "\n  " << term::dim("Usage: " + def.usage(std::string(cmd_name))) << "\n\n"
                              << term::bg_red("  ERROR ") << ' ' << e.what() << '\n';
                    return 2;
                }
                return cmd->handle();
            }
        }
        // ---- tinker (interactive REPL) ----
        if (cmd_name == "tinker") {
            std::cout << '\n' << term::bold("Caramel Framework") << " "
                      << term::dim("v0.1.0") << " — Interactive Shell\n"
                      << term::dim("Type \"help\" for commands, \"exit\" to quit.\n") << '\n';
            auto &svc = impl_->services;
            std::string input;
            auto trim = [](std::string &s) {
                while (!s.empty() && s.back() == ' ') s.pop_back();
                while (!s.empty() && s.front() == ' ') s.erase(0, 1);
            };
            auto arg_after = [](const std::string &s, std::string_view prefix) -> std::string {
                auto rest = s.substr(prefix.size());
                while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
                return rest;
            };
            while (true) {
                std::cout << term::green(">>> ") << std::flush;
                if (!std::getline(std::cin, input)) break;
                trim(input);
                if (input.empty()) continue;
                if (input == "exit" || input == "quit") break;
                try {
                // ---- help ----
                if (input == "help") {
                    std::cout << "\n  " << term::yellow("Container") << "\n"
                              << "  " << term::green("container:list") << "              List all bound services\n"
                              << "  " << term::green("container:has") << " <type>        Check if a service is bound\n"
                              << "\n  " << term::yellow("Config") << "\n"
                              << "  " << term::green("config.all") << "                  Show all config keys\n"
                              << "  " << term::green("config.get") << " <key>            Read a config value\n"
                              << "  " << term::green("config.set") << " <key> <value>    Set a config value\n"
                              << "  " << term::green("config.has") << " <key>            Check if a key exists\n"
                              << "\n  " << term::yellow("Cache") << "\n"
                              << "  " << term::green("cache.get") << " <key>             Read a cached value\n"
                              << "  " << term::green("cache.put") << " <key> <value>     Store a value\n"
                              << "  " << term::green("cache.has") << " <key>             Check if key is cached\n"
                              << "  " << term::green("cache.forget") << " <key>          Remove a cached key\n"
                              << "  " << term::green("cache.flush") << "                 Clear all cache\n"
                              << "  " << term::green("cache.increment") << " <key> [by]  Increment a counter\n"
                              << "  " << term::green("cache.decrement") << " <key> [by]  Decrement a counter\n"
                              << "\n  " << term::yellow("Database") << "\n"
                              << "  " << term::green("db") << " <sql>                    Execute raw SQL\n"
                              << "  " << term::green("schema:tables") << "               List database tables\n"
                              << "  " << term::green("schema:columns") << " <table>      List columns of a table\n"
                              << "\n  " << term::yellow("Routing & Application") << "\n"
                              << "  " << term::green("route:list") << "                  List registered routes\n"
                              << "  " << term::green("env") << "                         Show environment\n"
                              << "  " << term::green("exit") << "                        Exit the shell\n\n";
                }
                // ---- container ----
                else if (input == "container:list") {
                    auto names = svc.binding_names();
                    if (names.empty()) {
                        std::cout << "  " << term::dim("(no bindings)") << '\n';
                    } else {
                        std::cout << "  " << term::cyan("Registered bindings:") << " (" << names.size() << ")\n";
                        for (const auto &name : names)
                            std::cout << "  " << term::green("·") << " " << name << '\n';
                    }
                }
                else if (input.starts_with("container:has ")) {
                    auto type = arg_after(input, "container:has ");
                    bool found = svc.bound_name(type);
                    std::cout << "  " << type << ": " << (found ? term::green("bound") : term::red("not bound")) << '\n';
                }
                // ---- config ----
                else if (input == "config.all") {
                    auto cfg = svc.make<Config>();
                    const auto &map = cfg->all();
                    if (map.empty()) {
                        std::cout << "  " << term::dim("(no config loaded)") << '\n';
                    } else {
                        for (const auto &[k, v] : map)
                            std::cout << "  " << term::cyan(k) << " = " << v.as_string() << '\n';
                    }
                }
                else if (input.starts_with("config.get ")) {
                    auto key = arg_after(input, "config.get ");
                    auto val = svc.make<Config>()->get(key);
                    auto s = val.as_string();
                    if (s.empty() && !svc.make<Config>()->has(key))
                        std::cout << "  " << term::dim("(not found)") << '\n';
                    else
                        std::cout << "  " << term::green(key) << " = " << s << '\n';
                }
                else if (input.starts_with("config.set ")) {
                    auto rest = arg_after(input, "config.set ");
                    auto space = rest.find(' ');
                    if (space == std::string::npos) {
                        std::cout << "  " << term::yellow("Usage: config.set <key> <value>") << '\n';
                    } else {
                        auto key = rest.substr(0, space);
                        auto value = rest.substr(space + 1);
                        svc.make<Config>()->set(key, Config::Value(value));
                        std::cout << "  " << term::green(key) << " = " << value << '\n';
                    }
                }
                else if (input.starts_with("config.has ")) {
                    auto key = arg_after(input, "config.has ");
                    bool found = svc.make<Config>()->has(key);
                    std::cout << "  " << key << ": " << (found ? term::green("yes") : term::red("no")) << '\n';
                }
                // ---- cache ----
                else if (input.starts_with("cache.get ")) {
                    auto key = arg_after(input, "cache.get ");
                    auto cache = svc.make<Cache>();
                    auto val = cache->get(key);
                    if (val)
                        std::cout << "  " << term::green(key) << " = " << *val << '\n';
                    else
                        std::cout << "  " << term::dim("(not found)") << '\n';
                }
                else if (input.starts_with("cache.put ")) {
                    auto rest = arg_after(input, "cache.put ");
                    auto space = rest.find(' ');
                    if (space == std::string::npos) {
                        std::cout << "  " << term::yellow("Usage: cache.put <key> <value> [ttl_seconds]") << '\n';
                    } else {
                        auto key = rest.substr(0, space);
                        auto val_rest = rest.substr(space + 1);
                        int64_t ttl = 0;
                        auto last_space = val_rest.rfind(' ');
                        std::string value = val_rest;
                        if (last_space != std::string::npos) {
                            auto maybe_ttl = val_rest.substr(last_space + 1);
                            try {
                                std::size_t pos = 0;
                                ttl = std::stoll(maybe_ttl, &pos);
                                if (pos == maybe_ttl.size())
                                    value = val_rest.substr(0, last_space);
                                else
                                    ttl = 0;
                            } catch (...) { ttl = 0; }
                        }
                        svc.make<Cache>()->put(key, value, ttl);
                        std::cout << "  " << term::green("OK") << '\n';
                    }
                }
                else if (input.starts_with("cache.has ")) {
                    auto key = arg_after(input, "cache.has ");
                    bool found = svc.make<Cache>()->has(key);
                    std::cout << "  " << key << ": " << (found ? term::green("yes") : term::red("no")) << '\n';
                }
                else if (input.starts_with("cache.forget ")) {
                    auto key = arg_after(input, "cache.forget ");
                    svc.make<Cache>()->forget(key);
                    std::cout << "  " << term::green("OK") << '\n';
                }
                else if (input == "cache.flush") {
                    svc.make<Cache>()->flush();
                    std::cout << "  " << term::green("Cache flushed.") << '\n';
                }
                else if (input.starts_with("cache.increment ")) {
                    auto rest = arg_after(input, "cache.increment ");
                    auto space = rest.find(' ');
                    std::string key = (space == std::string::npos) ? rest : rest.substr(0, space);
                    int64_t by = 1;
                    if (space != std::string::npos)
                        try { by = std::stoll(rest.substr(space + 1)); } catch (...) {}
                    auto val = svc.make<Cache>()->increment(key, by);
                    std::cout << "  " << term::green(key) << " = " << val << '\n';
                }
                else if (input.starts_with("cache.decrement ")) {
                    auto rest = arg_after(input, "cache.decrement ");
                    auto space = rest.find(' ');
                    std::string key = (space == std::string::npos) ? rest : rest.substr(0, space);
                    int64_t by = 1;
                    if (space != std::string::npos)
                        try { by = std::stoll(rest.substr(space + 1)); } catch (...) {}
                    auto val = svc.make<Cache>()->decrement(key, by);
                    std::cout << "  " << term::green(key) << " = " << val << '\n';
                }
                // ---- database ----
                else if (input.starts_with("db ")) {
                    auto sql = arg_after(input, "db ");
                    auto conn = svc.make<db::Connection>();
                    auto rows = conn->select(sql, {});
                    if (rows.empty()) {
                        std::cout << "  " << term::dim("(empty result set)") << '\n';
                    } else {
                        const auto &cols = rows.front().column_names();
                        for (const auto &c : cols)
                            std::cout << "  " << term::cyan(c);
                        std::cout << '\n';
                        for (const auto &row : rows) {
                            for (const auto &c : cols)
                                std::cout << "  " << db::as_text(row[c]);
                            std::cout << '\n';
                        }
                    }
                }
                else if (input == "schema:tables") {
                    auto conn = svc.make<db::Connection>();
                    auto rows = conn->select(
                        "SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name", {});
                    if (rows.empty()) {
                        std::cout << "  " << term::dim("(no tables)") << '\n';
                    } else {
                        for (const auto &row : rows)
                            std::cout << "  " << term::green("·") << " " << db::as_text(row["name"]) << '\n';
                    }
                }
                else if (input.starts_with("schema:columns ")) {
                    auto table = arg_after(input, "schema:columns ");
                    auto conn = svc.make<db::Connection>();
                    auto rows = conn->select("PRAGMA table_info(" + table + ")", {});
                    if (rows.empty()) {
                        std::cout << "  " << term::dim("(table not found or no columns)") << '\n';
                    } else {
                        for (const auto &row : rows) {
                            std::cout << "  " << term::green(db::as_text(row["name"]))
                                      << " " << term::cyan(db::as_text(row["type"]));
                            if (db::as_text(row["notnull"]) == "1")
                                std::cout << " " << term::yellow("NOT NULL");
                            if (db::as_text(row["pk"]) == "1")
                                std::cout << " " << term::bold("PK");
                            auto dflt = db::as_text(row["dflt_value"]);
                            if (!dflt.empty())
                                std::cout << " " << term::dim("default=" + dflt);
                            std::cout << '\n';
                        }
                    }
                }
                // ---- routes & env ----
                else if (input == "route:list") {
                    auto all = routes();
                    for (const auto &r : all)
                        std::cout << "  " << term::green(r.method) << "\t" << r.path << '\n';
                }
                else if (input == "env") {
                    std::cout << "  " << term::cyan("APP_ENV") << "  = " << environment() << '\n';
                    const char *url = std::getenv("APP_URL");
                    std::cout << "  " << term::cyan("APP_URL") << "  = " << (url ? url : "(not set)") << '\n';
                    const char *debug = std::getenv("APP_DEBUG");
                    std::cout << "  " << term::cyan("APP_DEBUG") << " = " << (debug ? debug : "(not set)") << '\n';
                }
                else {
                    std::cout << "  " << term::yellow("Unknown command.") << " Type " << term::green("help") << " for available commands.\n";
                }
                } catch (const std::exception &e) {
                    std::cout << "  " << term::red(e.what()) << '\n';
                }
            }
            std::cout << term::dim("\nGoodbye.") << '\n';
            return 0;
        }
        // Unknown first arg that looks like a command (no leading '--')
        if (!cmd_name.starts_with("--") && cmd_name != "serve") {
            std::cerr << '\n' << term::bg_red("  ERROR ") << " Unknown command: " << cmd_name << '\n';
            return 1;
        }
    }
    // --- HTTP server --------------------------------------------------------
    std::string host = "127.0.0.1";
    std::string token;
    std::string server_backend = "sync";
    int port = 8000;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--host" || arg == "--port" || arg == "--ready-token" || arg == "--server") && i + 1 < argc) {
            const std::string value = argv[++i];
            if (arg == "--host")
                host = value;
            else if (arg == "--ready-token")
                token = value;
            else if (arg == "--server")
                server_backend = value;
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

    // --- Async server backend ------------------------------------------------
    if (server_backend == "async") {
        AsyncServer async_srv;
        async_srv.set_routes(impl_->route_entries, &impl_->global_middleware, &impl_->services);
        stopping = false;
        auto old_int = std::signal(SIGINT, on_signal);
        auto old_term = std::signal(SIGTERM, on_signal);
#ifdef __cpp_lib_jthread
        std::jthread shutdown([&](std::stop_token stop) {
            while (!stop.stop_requested() && !stopping)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (stopping)
                async_srv.stop();
        });
        const bool success = async_srv.listen(host, port);
        shutdown.request_stop();
        shutdown.join();
#else
        std::atomic<bool> shutdown_flag{false};
        std::thread shutdown([&] {
            while (!shutdown_flag.load() && !stopping)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (stopping)
                async_srv.stop();
        });
        const bool success = async_srv.listen(host, port);
        shutdown_flag.store(true);
        shutdown.join();
#endif
        std::signal(SIGINT, old_int);
        std::signal(SIGTERM, old_term);
        return success ? 0 : 1;
    }

    // --- Sync (httplib) server backend ---------------------------------------
    if (!token.empty())
        impl_->server.Get("/__caramel/ready", [token](const auto &, auto &res) {
            res.set_content(token, "text/plain");
        });
    // --- Static file serving from public/ ------------------------------------
    {
        namespace fs = std::filesystem;
        const auto &dir = impl_->public_dir_;
        if (fs::exists(dir) && fs::is_directory(dir))
            impl_->server.set_mount_point(impl_->public_mount_, dir);
    }
    if (!impl_->server.bind_to_port(host, port)) {
        std::cerr << "Cannot bind " << host << ':' << port
                  << "; check host and port availability.\n";
        return 1;
    }
    stopping = 0;
    auto old_int = std::signal(SIGINT, on_signal);
    auto old_term = std::signal(SIGTERM, on_signal);
#ifdef __cpp_lib_jthread
    std::jthread shutdown([&](std::stop_token stop) {
        while (!stop.stop_requested() && !stopping)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (stopping)
            impl_->server.stop();
    });
    const bool success = impl_->server.listen_after_bind();
    shutdown.request_stop();
    shutdown.join();
#else
    std::atomic<bool> shutdown_flag{false};
    std::thread shutdown([&] {
        while (!shutdown_flag.load() && !stopping)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (stopping)
            impl_->server.stop();
    });
    const bool success = impl_->server.listen_after_bind();
    shutdown_flag.store(true);
    shutdown.join();
#endif
    std::signal(SIGINT, old_int);
    std::signal(SIGTERM, old_term);
    return success ? 0 : 1;
}
// ---- Environment -----------------------------------------------------------
std::string Application::environment() const {
    if (const char *env = std::getenv("APP_ENV"))
        return env;
    return "production";
}
bool Application::is_environment(std::string_view env) const {
    return environment() == env;
}
bool Application::is_local() const { return is_environment("local"); }
bool Application::is_production() const { return is_environment("production"); }
bool Application::is_testing() const { return is_environment("testing"); }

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
