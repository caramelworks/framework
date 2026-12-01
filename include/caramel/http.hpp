#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace caramel {
class Container;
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
    Container &services();
    std::vector<RouteInfo> routes() const;
    int run(int argc, char **argv);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace caramel
