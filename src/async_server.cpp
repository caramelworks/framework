#include <caramel/http/async_server.hpp>
#include "http_internal.hpp"

#include <uv.h>
#include <llhttp.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// HTTP status reason phrases
// ---------------------------------------------------------------------------
static const char *reason_phrase(int status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 422: return "Unprocessable Entity";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    default:  return "Unknown";
    }
}

// ---------------------------------------------------------------------------
// Serialize a caramel::Response to an HTTP/1.1 wire-format string.
// ---------------------------------------------------------------------------
static std::string serialize_response(const Response &r, bool keep_alive) {
    std::string out;
    out.reserve(512 + r.body.size());
    out += "HTTP/1.1 ";
    out += std::to_string(r.status);
    out += ' ';
    out += reason_phrase(r.status);
    out += "\r\n";

    bool has_content_type = false;
    bool has_content_length = false;
    bool has_connection = false;

    for (const auto &[name, value] : r.headers) {
        // Handle Set-Cookie:N suffix convention.
        const auto colon = name.find(':');
        const std::string real_name =
            (colon != std::string::npos && name.substr(0, colon) == "Set-Cookie")
                ? "Set-Cookie"
                : name;
        out += real_name;
        out += ": ";
        out += value;
        out += "\r\n";
        auto ln = internal::lower(real_name);
        if (ln == "content-type") has_content_type = true;
        if (ln == "content-length") has_content_length = true;
        if (ln == "connection") has_connection = true;
    }

    if (!has_content_type && !r.content_type.empty()) {
        out += "Content-Type: ";
        out += r.content_type;
        out += "\r\n";
    }
    if (!has_content_length) {
        out += "Content-Length: ";
        out += std::to_string(r.body.size());
        out += "\r\n";
    }
    if (!has_connection) {
        out += keep_alive ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
    }
    out += "\r\n";
    out += r.body;
    return out;
}

// ---------------------------------------------------------------------------
// Forward declarations of connection types.
// ---------------------------------------------------------------------------
struct Connection;
struct WorkRequest;

// ---------------------------------------------------------------------------
// Server implementation.
// ---------------------------------------------------------------------------
// Defined as a separate struct to allow access from C-style libuv callbacks.
struct AsyncServerImpl {
    uv_loop_t loop{};
    uv_tcp_t server_handle{};
    uv_async_t stop_handle{};
    std::atomic<bool> running{false};

    std::vector<AsyncRouteEntry> routes;
    const std::vector<Application::Middleware> *global_mw = nullptr;
    Container *services = nullptr;

    // Find a matching route.
    const AsyncRouteEntry *find_route(const std::string &method,
                                      const std::string &path,
                                      std::map<std::string, std::string, std::less<>> &params) const {
        for (const auto &entry : routes) {
            if (entry.method != method) continue;
            params.clear();
            if (internal::match_route(entry.path, path, params))
                return &entry;
        }
        return nullptr;
    }
};

// ---------------------------------------------------------------------------
// Per-connection state.
// ---------------------------------------------------------------------------
struct Connection {
    uv_tcp_t handle{};
    llhttp_t parser{};
    llhttp_settings_t settings{};
    AsyncServerImpl *server = nullptr;

    // Accumulated request fields.
    std::string method;
    std::string url;
    std::string body;
    std::string current_header_field;
    std::map<std::string, std::string, std::less<>> headers;
    bool keep_alive = true;

    // Write state.
    bool writing = false;

    void reset() {
        method.clear();
        url.clear();
        body.clear();
        current_header_field.clear();
        headers.clear();
        keep_alive = true;
    }
};

// ---------------------------------------------------------------------------
// Work request — dispatched to thread pool via uv_queue_work.
// ---------------------------------------------------------------------------
struct WorkRequest {
    uv_work_t work{};
    Connection *conn = nullptr;

    // Copied from connection (safe across threads).
    std::string method;
    std::string url;
    std::string body;
    std::map<std::string, std::string, std::less<>> headers;
    bool keep_alive = true;

    // Result.
    std::string response_buf;
};

// ---------------------------------------------------------------------------
// Helpers.
// ---------------------------------------------------------------------------
// Forward declarations for circular callback references.
static void on_read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf);

static void close_connection(Connection *conn) {
    uv_close(reinterpret_cast<uv_handle_t *>(&conn->handle),
             [](uv_handle_t *h) { delete reinterpret_cast<Connection *>(h->data); });
}

static void alloc_cb(uv_handle_t *, size_t suggested, uv_buf_t *buf) {
    buf->base = new char[suggested];
    buf->len = suggested;
}

// ---------------------------------------------------------------------------
// Write callback — after response has been sent.
// ---------------------------------------------------------------------------
struct WriteContext {
    uv_write_t req{};
    Connection *conn = nullptr;
    char *buf_data = nullptr;
};

static void on_write_done(uv_write_t *req, int status) {
    auto *ctx = reinterpret_cast<WriteContext *>(req->data);
    auto *conn = ctx->conn;
    delete[] ctx->buf_data;
    delete ctx;
    conn->writing = false;

    if (status < 0 || !conn->keep_alive) {
        close_connection(conn);
        return;
    }
    // Keep-alive: reset parser and resume reading.
    conn->reset();
    llhttp_reset(&conn->parser);
    uv_read_start(reinterpret_cast<uv_stream_t *>(&conn->handle), alloc_cb, on_read);
}

// ---------------------------------------------------------------------------
// Write a response buffer to the connection.
// ---------------------------------------------------------------------------
static void write_response(Connection *conn, std::string response_buf) {
    conn->writing = true;
    auto *ctx = new WriteContext;
    ctx->conn = conn;
    ctx->req.data = ctx;

    // Allocate buffer that persists until write completes.
    ctx->buf_data = new char[response_buf.size()];
    std::memcpy(ctx->buf_data, response_buf.data(), response_buf.size());

    uv_buf_t buf = uv_buf_init(ctx->buf_data, static_cast<unsigned int>(response_buf.size()));
    uv_write(&ctx->req, reinterpret_cast<uv_stream_t *>(&conn->handle), &buf, 1, on_write_done);
}

// ---------------------------------------------------------------------------
// Parse URL into path and query string.
// ---------------------------------------------------------------------------
static void parse_url(const std::string &url, std::string &path,
                      std::map<std::string, std::string, std::less<>> &query) {
    auto qpos = url.find('?');
    path = (qpos != std::string::npos) ? url.substr(0, qpos) : url;
    if (qpos != std::string::npos) {
        auto qs = url.substr(qpos + 1);
        // Reuse parse_form for query string.
        query = internal::parse_form(qs);
    }
}

// ---------------------------------------------------------------------------
// Worker callback — runs on thread pool.
// ---------------------------------------------------------------------------
static void work_cb(uv_work_t *req) {
    auto *wr = reinterpret_cast<WorkRequest *>(req->data);
    auto *server = wr->conn->server;

    std::string path;
    std::map<std::string, std::string, std::less<>> query;
    parse_url(wr->url, path, query);

    // Route matching.
    std::map<std::string, std::string, std::less<>> params;
    auto *route = server->find_route(wr->method, path, params);

    if (!route) {
        Response not_found;
        not_found.status = 404;
        not_found.body = "Not Found";
        not_found.content_type = "text/plain; charset=utf-8";
        wr->response_buf = serialize_response(not_found, wr->keep_alive);
        return;
    }

    // Build caramel::Request.
    auto request = std::make_shared<Request>();
    request->method = wr->method;
    request->path = path;
    request->body = std::move(wr->body);
    request->headers = std::move(wr->headers);
    request->query = std::move(query);
    request->params.insert(params.begin(), params.end());

    // Run through middleware pipeline.
    auto scope = server->services->scope();
    scope.instance(request);

    try {
        auto response = internal::run_pipeline(*server->global_mw, route->route_mw,
                                               route->handler, *request, scope);
        wr->response_buf = serialize_response(response, wr->keep_alive);
    } catch (const HttpException &e) {
        Response err;
        err.status = e.status();
        err.body = e.what();
        err.content_type = "text/plain; charset=utf-8";
        wr->response_buf = serialize_response(err, wr->keep_alive);
    } catch (const std::exception &e) {
        Response err;
        err.status = 500;
        err.body = "Server Error";
        err.content_type = "text/plain; charset=utf-8";
        wr->response_buf = serialize_response(err, false);
    }
}

// ---------------------------------------------------------------------------
// After-work callback — runs on event loop, writes response.
// ---------------------------------------------------------------------------
static void after_work_cb(uv_work_t *req, int /*status*/) {
    auto *wr = reinterpret_cast<WorkRequest *>(req->data);
    auto *conn = wr->conn;
    auto response = std::move(wr->response_buf);
    delete wr;

    write_response(conn, std::move(response));
}

// ---------------------------------------------------------------------------
// llhttp parser callbacks.
// ---------------------------------------------------------------------------
static int on_url(llhttp_t *parser, const char *at, size_t length) {
    auto *conn = reinterpret_cast<Connection *>(parser->data);
    conn->url.append(at, length);
    return 0;
}

static int on_header_field(llhttp_t *parser, const char *at, size_t length) {
    auto *conn = reinterpret_cast<Connection *>(parser->data);
    conn->current_header_field.assign(at, length);
    return 0;
}

static int on_header_value(llhttp_t *parser, const char *at, size_t length) {
    auto *conn = reinterpret_cast<Connection *>(parser->data);
    conn->headers[internal::lower(conn->current_header_field)] = std::string(at, length);
    return 0;
}

static int on_body(llhttp_t *parser, const char *at, size_t length) {
    auto *conn = reinterpret_cast<Connection *>(parser->data);
    conn->body.append(at, length);
    return 0;
}

static int on_message_complete(llhttp_t *parser) {
    auto *conn = reinterpret_cast<Connection *>(parser->data);
    conn->method = std::string(llhttp_method_name(static_cast<llhttp_method_t>(parser->method)));
    // Uppercase the method.
    std::ranges::transform(conn->method, conn->method.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    conn->keep_alive = llhttp_should_keep_alive(parser);

    // Stop reading while we process this request.
    uv_read_stop(reinterpret_cast<uv_stream_t *>(&conn->handle));

    // Dispatch to thread pool.
    auto *wr = new WorkRequest;
    wr->work.data = wr;
    wr->conn = conn;
    wr->method = conn->method;
    wr->url = conn->url;
    wr->body = std::move(conn->body);
    wr->headers = std::move(conn->headers);
    wr->keep_alive = conn->keep_alive;

    uv_queue_work(&conn->server->loop, &wr->work, work_cb, after_work_cb);

    return 0;
}

// ---------------------------------------------------------------------------
// Read callback — feed data to llhttp.
// ---------------------------------------------------------------------------
static void on_read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf) {
    auto *conn = reinterpret_cast<Connection *>(stream->data);

    if (nread < 0) {
        delete[] buf->base;
        close_connection(conn);
        return;
    }
    if (nread == 0) {
        delete[] buf->base;
        return;
    }

    auto err = llhttp_execute(&conn->parser, buf->base, static_cast<size_t>(nread));
    delete[] buf->base;

    if (err != HPE_OK && err != HPE_PAUSED) {
        close_connection(conn);
    }
}

// ---------------------------------------------------------------------------
// New connection callback.
// ---------------------------------------------------------------------------
static void on_connection(uv_stream_t *server_stream, int status) {
    if (status < 0) return;

    auto *impl = reinterpret_cast<AsyncServerImpl *>(server_stream->data);

    auto *conn = new Connection;
    conn->server = impl;
    conn->handle.data = conn;

    uv_tcp_init(&impl->loop, &conn->handle);
    uv_tcp_nodelay(&conn->handle, 1);

    if (uv_accept(server_stream, reinterpret_cast<uv_stream_t *>(&conn->handle)) != 0) {
        close_connection(conn);
        return;
    }

    // Set up llhttp parser.
    llhttp_settings_init(&conn->settings);
    conn->settings.on_url = on_url;
    conn->settings.on_header_field = on_header_field;
    conn->settings.on_header_value = on_header_value;
    conn->settings.on_body = on_body;
    conn->settings.on_message_complete = on_message_complete;
    llhttp_init(&conn->parser, HTTP_REQUEST, &conn->settings);
    conn->parser.data = conn;

    uv_read_start(reinterpret_cast<uv_stream_t *>(&conn->handle), alloc_cb, on_read);
}

// ---------------------------------------------------------------------------
// Stop handle callback.
// ---------------------------------------------------------------------------
static void on_stop(uv_async_t *handle) {
    auto *impl = reinterpret_cast<AsyncServerImpl *>(handle->data);
    uv_close(reinterpret_cast<uv_handle_t *>(&impl->server_handle), nullptr);
    uv_close(reinterpret_cast<uv_handle_t *>(&impl->stop_handle), nullptr);
}

// ---------------------------------------------------------------------------
// AsyncServer public interface.
// ---------------------------------------------------------------------------
AsyncServer::AsyncServer() : impl_(std::make_unique<AsyncServerImpl>()) {}
AsyncServer::~AsyncServer() = default;

void AsyncServer::set_routes(std::vector<AsyncRouteEntry> routes,
                             const std::vector<Application::Middleware> *global_mw,
                             Container *services) {
    impl_->routes = std::move(routes);
    impl_->global_mw = global_mw;
    impl_->services = services;
}

bool AsyncServer::listen(const std::string &host, int port) {
    // Size libuv thread pool.  Use 4x cores (capped at 128) to keep handlers
    // from starving when some do blocking I/O.
    auto hw = std::thread::hardware_concurrency();
    int pool_size = std::min(1024, static_cast<int>(hw > 0 ? hw * 128 : 512));
    std::string pool_str = std::to_string(pool_size);
    setenv("UV_THREADPOOL_SIZE", pool_str.c_str(), 1); // 1 = overwrite

    uv_loop_init(&impl_->loop);

    // Server socket.
    uv_tcp_init(&impl_->loop, &impl_->server_handle);
    impl_->server_handle.data = impl_.get();

    struct sockaddr_storage addr{};
    if (uv_ip4_addr(host.c_str(), port, reinterpret_cast<struct sockaddr_in *>(&addr)) != 0 &&
        uv_ip6_addr(host.c_str(), port, reinterpret_cast<struct sockaddr_in6 *>(&addr)) != 0) {
        std::cerr << "Invalid address: " << host << '\n';
        return false;
    }

    if (uv_tcp_bind(&impl_->server_handle, reinterpret_cast<const struct sockaddr *>(&addr), 0) != 0) {
        std::cerr << "Cannot bind " << host << ':' << port << '\n';
        return false;
    }

    // Backlog of 512 pending connections.
    if (uv_listen(reinterpret_cast<uv_stream_t *>(&impl_->server_handle), 512, on_connection) != 0) {
        std::cerr << "Cannot listen on " << host << ':' << port << '\n';
        return false;
    }

    // Async handle for stop().
    uv_async_init(&impl_->loop, &impl_->stop_handle, on_stop);
    impl_->stop_handle.data = impl_.get();

    impl_->running = true;
    std::cout << "Async server listening on " << host << ':' << port
              << " (threads: " << pool_size << ")\n";

    // Run event loop — blocks until all handles are closed.
    uv_run(&impl_->loop, UV_RUN_DEFAULT);

    uv_loop_close(&impl_->loop);
    impl_->running = false;
    return true;
}

void AsyncServer::stop() {
    if (impl_->running) {
        uv_async_send(&impl_->stop_handle);
    }
}

} // namespace caramel
