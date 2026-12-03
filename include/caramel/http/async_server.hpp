#pragma once
#include <caramel/container.hpp>
#include <caramel/http.hpp>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace caramel {

// A backend-agnostic route entry.
struct AsyncRouteEntry {
    std::string method;
    std::string path;
    Application::ScopedHandler handler;
    std::vector<Application::Middleware> route_mw;
};

// Async HTTP server backed by libuv (event loop I/O) + llhttp (HTTP parsing).
// Handles accept/read/write on the event loop thread and dispatches route
// handlers to the libuv thread pool via uv_queue_work.
class AsyncServer {
  public:
    AsyncServer();
    ~AsyncServer();

    void set_routes(std::vector<AsyncRouteEntry> routes,
                    const std::vector<Application::Middleware> *global_mw,
                    Container *services);

    // Bind and listen.  Blocks until stop() is called.  Returns true on clean exit.
    bool listen(const std::string &host, int port);
    void stop();

  private:
    friend struct AsyncServerImpl;
    std::unique_ptr<struct AsyncServerImpl> impl_;
};

} // namespace caramel
