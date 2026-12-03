#pragma once
// Shared utilities used by both httplib (sync) and async server backends.
#include <caramel/container.hpp>
#include <caramel/http.hpp>
#include <map>
#include <string>
#include <string_view>

namespace caramel::internal {

std::string lower(std::string s);
std::string url_decode(std::string_view s);
std::map<std::string, std::string, std::less<>> parse_form(std::string_view body);

Response run_pipeline(const std::vector<Application::Middleware> &global_mw,
                      const std::vector<Application::Middleware> &route_mw,
                      const Application::ScopedHandler &handler,
                      const Request &req, Container &scope);

// A backend-agnostic route entry stored by Application for use by any server.
struct RouteEntry {
    std::string method;
    std::string path;
    Application::ScopedHandler handler;
    std::vector<Application::Middleware> route_mw;
};

// Match a registered route pattern (with :param segments) against a request path.
// Returns true and fills params if matched.
bool match_route(const std::string &pattern, const std::string &path,
                 std::map<std::string, std::string, std::less<>> &params);

} // namespace caramel::internal
