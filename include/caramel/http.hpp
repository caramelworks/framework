#pragma once
#include <caramel/console/command.hpp>
#include <caramel/container.hpp>
#include <caramel/database/connection.hpp>
#include <caramel/service_provider.hpp>
#include <caramel/validation/validator.hpp>
#include <caramel/http/signed_url.hpp>
#include <caramel/support/json.hpp>
#include <caramel/view.hpp>
#include <chrono>
#include <concepts>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// Routing helpers (used by resource<C>() and model-binding overloads)
// ---------------------------------------------------------------------------
namespace detail {

// Convert a plural resource name to its singular form.
// e.g. "users" → "user", "categories" → "category", "photos" → "photo"
inline std::string route_singular(std::string_view name) {
    // Use only the last path segment
    size_t slash = name.rfind('/');
    std::string_view s = (slash == std::string_view::npos) ? name : name.substr(slash + 1);
    if (s.size() > 3 && s.ends_with("ies"))
        return std::string(s.substr(0, s.size() - 3)) + "y";
    if (s.size() > 2 && (s.ends_with("ses") || s.ends_with("xes") ||
                          s.ends_with("zes") || s.ends_with("ches") || s.ends_with("shes")))
        return std::string(s.substr(0, s.size() - 2));
    if (s.size() > 1 && s.ends_with('s'))
        return std::string(s.substr(0, s.size() - 1));
    return std::string(s);
}

// Extract the last :param segment name from a route path.
// "/users/:user_id" → "user_id";  "/a/:b/c/:d" → "d"
inline std::string last_route_param(std::string_view path) {
    size_t colon = path.rfind(':');
    if (colon == std::string_view::npos) return "id";
    size_t slash = path.find('/', colon);
    if (slash == std::string_view::npos)
        return std::string(path.substr(colon + 1));
    return std::string(path.substr(colon + 1, slash - colon - 1));
}

} // namespace detail

// A Model type M that exposes M::find(Connection&, int64_t) -> optional<M>.
template <typename M>
concept DatabaseModel = requires(db::Connection &conn, int64_t id) {
    { M::find(conn, id) } -> std::same_as<std::optional<M>>;
};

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

    // Returns true when the client signals it expects a JSON response via
    // the Accept header ("application/json" or "application/*" or "*/*+json").
    bool wants_json() const {
        auto accept = header("accept");
        return accept.find("application/json") != std::string::npos ||
               accept.find("application/*")    != std::string::npos ||
               accept.find("+json")            != std::string::npos;
    }
    // Returns true when the request body is JSON OR the client wants JSON.
    bool expects_json() const { return is_json() || wants_json(); }
    // Returns true for XMLHttpRequest clients (jQuery, Axios without explicit Accept).
    bool ajax() const {
        return header("x-requested-with") == "XMLHttpRequest";
    }

    // Extract the bearer token from the Authorization header.
    std::string bearerToken() const {
        auto auth = header("authorization");
        if (auth.size() > 7 && auth.substr(0, 7) == "Bearer ")
            return auth.substr(7);
        return "";
    }

    // Check if the request uses the given HTTP method (case-insensitive).
    bool isMethod(std::string_view m) const {
        if (method.size() != m.size()) return false;
        for (size_t i = 0; i < m.size(); ++i)
            if (std::toupper(static_cast<unsigned char>(method[i])) !=
                std::toupper(static_cast<unsigned char>(m[i]))) return false;
        return true;
    }

    // Returns the request path (alias for path field).
    std::string url() const { return path; }

    // Returns the full URL including query string.
    std::string fullUrl() const {
        if (query.empty()) return path;
        std::string u = path + "?";
        bool first = true;
        for (const auto &[k, v] : query) {
            if (!first) u += "&";
            u += k + "=" + v;
            first = false;
        }
        return u;
    }

    // Returns true if the given key is absent from the input.
    bool missing(std::string_view key) const { return !filled(key); }

    // Retrieve a value from the request body (JSON or form-encoded).
    // Returns default_val when the key is absent.
    std::string input(std::string_view key, std::string default_val = "") const;
    std::optional<std::string> input_opt(std::string_view key) const;
    // Retrieve an integer value from the request body.
    int integer(std::string_view key, int default_val = 0) const {
        auto v = input_opt(key);
        if (!v || v->empty()) return default_val;
        try { size_t pos = 0; int r = std::stoi(*v, &pos); return pos == v->size() ? r : default_val; }
        catch (...) { return default_val; }
    }
    // Retrieve a floating-point value from the request body.
    double number(std::string_view key, double default_val = 0.0) const {
        auto v = input_opt(key);
        if (!v || v->empty()) return default_val;
        try { size_t pos = 0; double r = std::stod(*v, &pos); return pos == v->size() ? r : default_val; }
        catch (...) { return default_val; }
    }
    // Retrieve a boolean value from the request body.
    // "1", "true", "on", "yes" → true; everything else → false.
    bool boolean(std::string_view key, bool default_val = false) const {
        auto v = input_opt(key);
        if (!v) return default_val;
        return *v == "1" || *v == "true" || *v == "on" || *v == "yes";
    }
    // True if key exists in the body and its value is non-empty.
    bool filled(std::string_view key) const;
    // All top-level key/value pairs from the body (string values only for
    // JSON objects; arrays and nested objects are skipped).
    std::map<std::string, std::string, std::less<>> all_input() const;

    // Return only the specified keys from all_input().
    std::map<std::string, std::string, std::less<>>
    only(std::initializer_list<std::string_view> keys) const {
        auto m = all_input();
        std::map<std::string, std::string, std::less<>> result;
        for (auto k : keys) {
            auto it = m.find(k);
            if (it != m.end()) result[std::string(k)] = it->second;
        }
        return result;
    }
    // Return all_input() minus the specified keys.
    std::map<std::string, std::string, std::less<>>
    except(std::initializer_list<std::string_view> keys) const {
        auto m = all_input();
        for (auto k : keys) m.erase(std::string(k));
        return m;
    }
    // Return true if any of the given keys are present and non-empty.
    bool has_any(std::initializer_list<std::string_view> keys) const {
        for (auto k : keys)
            if (filled(k)) return true;
        return false;
    }
    // Return true if all of the given keys are present and non-empty.
    bool has_all(std::initializer_list<std::string_view> keys) const {
        for (auto k : keys)
            if (!filled(k)) return false;
        return true;
    }

    // Execute callback if key exists in input.
    template <typename F>
    const Request &whenHas(std::string_view key, F &&callback) const {
        if (filled(key)) callback(*this);
        return *this;
    }
    // Execute callback if key exists and is non-empty.
    template <typename F>
    const Request &whenFilled(std::string_view key, F &&callback) const {
        auto v = input_opt(key);
        if (v && !v->empty()) callback(*this);
        return *this;
    }
    // Merge values into request input (overwrites existing keys).
    void merge(const std::map<std::string, std::string> &values);
    // Merge values only if key doesn't already exist.
    void mergeIfMissing(const std::map<std::string, std::string> &values);

    // Client IP address.
    std::string ip() const {
        auto forwarded = header("x-forwarded-for");
        if (!forwarded.empty()) {
            auto comma = forwarded.find(',');
            return comma != std::string::npos ? forwarded.substr(0, comma) : forwarded;
        }
        return remote_addr;
    }
    // User-Agent header.
    std::string userAgent() const { return header("user-agent"); }
    // True if request was made over HTTPS.
    bool secure() const {
        return header("x-forwarded-proto") == "https" || header("x-forwarded-ssl") == "on";
    }
    // The host (from Host header or remote_addr).
    std::string host() const { return header("host", remote_addr); }
    // Returns a string input value (alias for input).
    std::string str(std::string_view key, std::string default_val = "") const { return input(key, default_val); }
    // Returns a float value from input.
    float float_(std::string_view key, float default_val = 0.0f) const {
        auto v = input_opt(key);
        if (!v || v->empty()) return default_val;
        try { size_t pos = 0; float r = std::stof(*v, &pos); return pos == v->size() ? r : default_val; }
        catch (...) { return default_val; }
    }
    // Retrieve an array of values from JSON input.
    std::vector<std::string> array(std::string_view key) const {
        std::vector<std::string> result;
        // Try JSON parsing
        if (is_json()) {
            auto val = json::parse(body);
            if (val.is_object()) {
                auto it = val.as_object().find(std::string(key));
                if (it != val.as_object().end() && it->second.is_array()) {
                    for (const auto &elem : it->second.as_array()) {
                        if (elem.is_string()) result.push_back(elem.as_string());
                        else result.push_back(json::serialize(elem));
                    }
                }
            }
        }
        return result;
    }
    // Returns all input keys.
    std::vector<std::string> keys() const {
        std::vector<std::string> result;
        for (const auto &[k, v] : all_input()) result.push_back(k);
        return result;
    }

    // Validate the request body against the given rules (same syntax as
    // Validator::make). Returns the validated input map on success; throws
    // ValidationException on failure.
    // Example:
    //   auto data = req.validate({{"name", {"required", "max:255"}},
    //                             {"age",  {"required", "integer", "min:0"}}});
    Validator::Input validate(const Validator::Rules &rules) const {
        Validator::Input in;
        for (const auto &[k, v] : all_input()) in[k] = v;
        return Validator::make(in, rules).validated();
    }
};

// ---------------------------------------------------------------------------
// HttpException — throw to abort with a specific HTTP status
// ---------------------------------------------------------------------------
class HttpException : public std::runtime_error {
  public:
    explicit HttpException(int status_code, std::string message = "")
        : std::runtime_error(message.empty() ? default_message(status_code)
                                              : message),
          status_(status_code) {}
    int status() const noexcept { return status_; }
  private:
    int status_;
    static const char *default_message(int code) {
        switch (code) {
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 409: return "Conflict";
        case 410: return "Gone";
        case 422: return "Unprocessable Entity";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default:  return "HTTP Error";
        }
    }
};

// Throw HttpException with the given status.
[[noreturn]] inline void abort(int status, std::string message = "") {
    throw HttpException(status, std::move(message));
}
// Throw if condition is true.
inline void abort_if(bool condition, int status, std::string message = "") {
    if (condition) ::caramel::abort(status, std::move(message));
}
// Throw unless condition is true.
inline void abort_unless(bool condition, int status, std::string message = "") {
    if (!condition) ::caramel::abort(status, std::move(message));
}

struct Response {
    std::string body;
    int status = 200;
    std::string content_type = "text/plain; charset=utf-8";
    std::map<std::string, std::string> headers;

    static Response json(std::string json_body, int status = 200) {
        return Response{std::move(json_body), status, "application/json", {}};
    }
    static Response json(const char *json_body, int status = 200) {
        return json(std::string(json_body), status);
    }
    // Serialize a JsonValue (object, array, etc.) to a JSON response.
    static Response json(const json::JsonValue &value, int status = 200) {
        return Response{json::serialize(value), status, "application/json", {}};
    }
    static Response redirect(std::string url, int status = 302) {
        Response r{"", status, "text/plain", {}};
        r.headers["Location"] = std::move(url);
        return r;
    }
    static Response html(std::string body, int status = 200) {
        return Response{std::move(body), status, "text/html; charset=utf-8", {}};
    }
    static Response view(std::string template_name, view::TemplateMap data = {},
                         int status = 200) {
        view::Engine engine("resources/views");
        auto body = engine.render(template_name, data);
        return html(std::move(body), status);
    }
    static Response text(std::string body, int status = 200) {
        return Response{std::move(body), status, "text/plain; charset=utf-8", {}};
    }
    static Response ok(std::string body, int status = 200) {
        return text(std::move(body), status);
    }
    // 204 No Content
    static Response no_content() {
        return Response{"", 204, "text/plain", {}};
    }
    // 201 Created with optional Location header and optional body
    static Response created(std::string location = "", std::string body = "") {
        Response r{std::move(body), 201,
                   body.empty() ? "text/plain" : "text/plain; charset=utf-8", {}};
        if (!location.empty()) r.headers["Location"] = std::move(location);
        return r;
    }
    // 202 Accepted
    static Response accepted(std::string body = "") {
        return Response{std::move(body), 202, "text/plain; charset=utf-8", {}};
    }

    // Serve a file inline with auto-detected Content-Type.
    static Response file(const std::filesystem::path &path, int status = 200) {
        std::ifstream f(path, std::ios::binary);
        if (!f)
            return Response{"Not Found", 404, "text/plain; charset=utf-8", {}};
        std::string body{std::istreambuf_iterator<char>(f), {}};
        return Response{std::move(body), status, mime_type(path), {}};
    }

    // Serve a file as a download (Content-Disposition: attachment).
    static Response download(const std::filesystem::path &path,
                             std::string download_name = "") {
        if (download_name.empty())
            download_name = path.filename().string();
        auto r = file(path);
        if (r.status == 200) {
            r.headers["Content-Disposition"] =
                "attachment; filename=\"" + escape_header(download_name) + "\"";
        }
        return r;
    }

    // Redirect to a path with an HTTP status (default 302).
    static Response redirect_to(std::string url, int status = 302) {
        return redirect(std::move(url), status);
    }

    // Stream download: generate content via callback.
    static Response stream_download(std::function<std::string()> generator,
                                    const std::string &filename,
                                    const std::string &ct = "application/octet-stream") {
        auto body = generator();
        Response r{std::move(body), 200, ct, {}};
        r.headers["Content-Disposition"] =
            "attachment; filename=\"" + escape_header(filename) + "\"";
        return r;
    }

    // Set multiple headers at once.
    Response &with_headers(const std::map<std::string, std::string> &hdrs) & {
        for (const auto &[k, v] : hdrs) headers[k] = v;
        return *this;
    }
    Response with_headers(const std::map<std::string, std::string> &hdrs) && {
        for (const auto &[k, v] : hdrs) headers[k] = v;
        return std::move(*this);
    }

    // Remove a header.
    Response &without_header(const std::string &name) & {
        headers.erase(name);
        return *this;
    }
    Response without_header(const std::string &name) && {
        headers.erase(name);
        return std::move(*this);
    }

    // Remove a cookie by setting it expired.
    Response &without_cookie(const std::string &name, const std::string &path = "/") & {
        return with_cookie(name + "=; Path=" + path + "; Expires=Thu, 01 Jan 1970 00:00:00 GMT; Max-Age=0");
    }
    Response without_cookie(const std::string &name, const std::string &path = "/") && {
        return std::move(*this).with_cookie(name + "=; Path=" + path + "; Expires=Thu, 01 Jan 1970 00:00:00 GMT; Max-Age=0");
    }

    // ---- Fluent builder methods --------------------------------------------
    // Set (or overwrite) a single response header; returns *this for chaining.
    Response &with_header(std::string name, std::string value) & {
        headers[std::move(name)] = std::move(value);
        return *this;
    }
    Response with_header(std::string name, std::string value) && {
        headers[std::move(name)] = std::move(value);
        return std::move(*this);
    }

    // Set the HTTP status code; returns *this for chaining.
    Response &with_status(int s) & { status = s; return *this; }
    Response  with_status(int s) && { status = s; return std::move(*this); }

    // Set the Content-Type header.
    Response &with_content_type(std::string ct) & {
        content_type = std::move(ct);
        return *this;
    }
    Response  with_content_type(std::string ct) && {
        content_type = std::move(ct);
        return std::move(*this);
    }

    // Append a Set-Cookie header.  Pass a pre-formatted cookie string
    // (e.g. "session=abc; Path=/; HttpOnly") or use the named overload:
    //   resp.with_cookie("name", "value", {{"Path","/"}, {"HttpOnly",""}})
    Response &with_cookie(const std::string &cookie_string) & {
        // Multiple Set-Cookie headers are allowed; use a unique key per value.
        headers["Set-Cookie:" + std::to_string(headers.size())] = cookie_string;
        return *this;
    }
    Response  with_cookie(const std::string &cookie_string) && {
        headers["Set-Cookie:" + std::to_string(headers.size())] = cookie_string;
        return std::move(*this);
    }
    // Named cookie helper with optional attribute map.
    Response &with_cookie(const std::string &name, const std::string &value,
                          std::map<std::string, std::string> attrs = {{"Path", "/"}}) & {
        std::string s = name + "=" + value;
        for (const auto &[k, v] : attrs)
            s += "; " + k + (v.empty() ? "" : "=" + v);
        return with_cookie(s);
    }
    Response  with_cookie(const std::string &name, const std::string &value,
                          std::map<std::string, std::string> attrs = {{"Path", "/"}}) && {
        std::string s = name + "=" + value;
        for (const auto &[k, v] : attrs)
            s += "; " + k + (v.empty() ? "" : "=" + v);
        return std::move(*this).with_cookie(s);
    }

  private:
    // Minimal MIME type lookup by file extension.
    static std::string mime_type(const std::filesystem::path &p) {
        const auto ext = p.extension().string();
        if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
        if (ext == ".css")  return "text/css; charset=utf-8";
        if (ext == ".js")   return "application/javascript; charset=utf-8";
        if (ext == ".json") return "application/json";
        if (ext == ".xml")  return "application/xml";
        if (ext == ".pdf")  return "application/pdf";
        if (ext == ".png")  return "image/png";
        if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
        if (ext == ".gif")  return "image/gif";
        if (ext == ".svg")  return "image/svg+xml";
        if (ext == ".ico")  return "image/x-icon";
        if (ext == ".webp") return "image/webp";
        if (ext == ".txt")  return "text/plain; charset=utf-8";
        if (ext == ".csv")  return "text/csv";
        if (ext == ".zip")  return "application/zip";
        if (ext == ".gz")   return "application/gzip";
        if (ext == ".wasm") return "application/wasm";
        return "application/octet-stream";
    }
    static std::string escape_header(const std::string &s) {
        std::string out;
        for (char c : s) {
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        return out;
    }
};

struct RouteInfo {
    std::string method;
    std::string path;
    std::string name;        // optional named route (empty if unnamed)
    int middleware_count{0}; // number of route-level middleware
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
    // ---- Typed controller member-function registration (all HTTP verbs) ----
#define CARAMEL_APP_CTRL_VERB_(verb)                                                  \
    template <class C>                                                                 \
    void verb(std::string path, Response (C::*action)(const Request &)) {             \
        if (!action) throw std::invalid_argument("action must not be null");           \
        verb(std::move(path), [action](const Request &req, Container &sc) {           \
            return (sc.make<C>().get()->*action)(req);                                \
        });                                                                            \
    }                                                                                  \
    template <class C>                                                                 \
    void verb(std::string path, Response (C::*action)(const Request &) const) {       \
        if (!action) throw std::invalid_argument("action must not be null");           \
        verb(std::move(path), [action](const Request &req, Container &sc) {           \
            return (sc.make<C>().get()->*action)(req);                                \
        });                                                                            \
    }

    CARAMEL_APP_CTRL_VERB_(get)
    CARAMEL_APP_CTRL_VERB_(post)
    CARAMEL_APP_CTRL_VERB_(put)
    CARAMEL_APP_CTRL_VERB_(patch)
    CARAMEL_APP_CTRL_VERB_(delete_)
#undef CARAMEL_APP_CTRL_VERB_

    // ---- resource<C>(name) — registers all 7 RESTful routes ----------------
    // Routes are only registered for methods that actually exist on C.
    // PUT and PATCH are both registered for update.
    template <class C>
    void resource(std::string name) {
        if (!name.starts_with('/')) name = '/' + name;
        std::string param = ":" + detail::route_singular(name) + "_id";
        if constexpr (requires(C &c, const Request &r) {
                          { c.index(r) } -> std::convertible_to<Response>;
                      })
            get(name, &C::index);
        if constexpr (requires(C &c, const Request &r) {
                          { c.create(r) } -> std::convertible_to<Response>;
                      })
            get(name + "/create", &C::create);
        if constexpr (requires(C &c, const Request &r) {
                          { c.store(r) } -> std::convertible_to<Response>;
                      })
            post(name, &C::store);
        if constexpr (requires(C &c, const Request &r) {
                          { c.show(r) } -> std::convertible_to<Response>;
                      })
            get(name + "/" + param, &C::show);
        if constexpr (requires(C &c, const Request &r) {
                          { c.edit(r) } -> std::convertible_to<Response>;
                      })
            get(name + "/" + param + "/edit", &C::edit);
        if constexpr (requires(C &c, const Request &r) {
                          { c.update(r) } -> std::convertible_to<Response>;
                      }) {
            put(name + "/" + param, &C::update);
            patch(name + "/" + param, &C::update);
        }
        if constexpr (requires(C &c, const Request &r) {
                          { c.destroy(r) } -> std::convertible_to<Response>;
                      })
            delete_(name + "/" + param, &C::destroy);
    }

    // ---- Model-binding overloads: action receives (Request, Model) ---------
    // The last :param in the path is used to look up the model by id.
    // Requires db::Connection to be bound in the container.
#define CARAMEL_APP_MODEL_VERB_(verb)                                                      \
    template <class C, DatabaseModel M>                                                     \
    void verb(std::string path, Response (C::*action)(const Request &, M)) {               \
        if (!action) throw std::invalid_argument("action must not be null");                \
        auto param = detail::last_route_param(path);                                        \
        verb(std::move(path), [action, param](const Request &req, Container &sc) {         \
            auto conn = sc.make<db::Connection>();                                          \
            int64_t id = std::stoll(req.param(param));                                     \
            auto model = M::find(*conn, id);                                                \
            if (!model) return Response{"Not Found", 404, "text/plain", {}};               \
            return (sc.make<C>().get()->*action)(req, *model);                             \
        });                                                                                  \
    }                                                                                        \
    template <class C, DatabaseModel M>                                                     \
    void verb(std::string path, Response (C::*action)(const Request &, const M &)) {       \
        if (!action) throw std::invalid_argument("action must not be null");                \
        auto param = detail::last_route_param(path);                                        \
        verb(std::move(path), [action, param](const Request &req, Container &sc) {         \
            auto conn = sc.make<db::Connection>();                                          \
            int64_t id = std::stoll(req.param(param));                                     \
            auto model = M::find(*conn, id);                                                \
            if (!model) return Response{"Not Found", 404, "text/plain", {}};               \
            return (sc.make<C>().get()->*action)(req, *model);                             \
        });                                                                                  \
    }

    CARAMEL_APP_MODEL_VERB_(get)
    CARAMEL_APP_MODEL_VERB_(post)
    CARAMEL_APP_MODEL_VERB_(put)
    CARAMEL_APP_MODEL_VERB_(patch)
    CARAMEL_APP_MODEL_VERB_(delete_)
#undef CARAMEL_APP_MODEL_VERB_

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

    // ---- Named routes and URL generation -----------------------------------
    // Register a GET/POST/etc route with an explicit name.
    // Example: app.route_name("users.show", "GET", "/users/:id", handler);
    void route_name(std::string name, std::string method, std::string path, Handler h);
    void route_name(std::string name, std::string method, std::string path, ScopedHandler h);
    // Generate a URL path for a named route, substituting :param placeholders.
    // Example: app.url("users.show", {{"id", "42"}}) → "/users/42"
    std::string url(const std::string &name,
                    const std::map<std::string, std::string> &params = {}) const;

    // Generate a signed URL for a named route.
    // Uses APP_KEY env var (or set_key()) as the HMAC-SHA256 key.
    // Uses APP_URL env var (or set_base_url()) as scheme+host prefix.
    std::string signed_route(const std::string &name,
                             const std::map<std::string, std::string> &params = {}) const;
    // Generate a signed URL that expires after ttl seconds.
    std::string temporary_signed_route(const std::string &name,
                                       std::chrono::seconds ttl,
                                       const std::map<std::string, std::string> &params = {}) const;
    // Verify URL has a valid, non-expired signature.
    bool has_valid_signature(const std::string &full_url) const;
    // Set the base URL for signed URL generation (default: APP_URL env or "http://localhost").
    void set_base_url(std::string base_url);
    // Set the application key (default: APP_KEY env var).
    void set_key(std::string key);

    // ---- Environment -------------------------------------------------------
    // Returns the current application environment (APP_ENV env var, default "production").
    std::string environment() const;
    bool is_environment(std::string_view env) const;
    bool is_local() const;
    bool is_production() const;
    bool is_testing() const;

    // Register a console command (accessible as `caramel artisan <name>` or via app binary).
    template <std::derived_from<console::Command> C>
    void command() {
        add_command(std::make_unique<C>());
    }

    // ---- Config optimization -----------------------------------------------
    // Set the directory scanned by config:cache (default: "config").
    void config_path(std::string path);
    // Set the directory for optimization caches (default: "bootstrap/cache").
    void optimize_path(std::string path);

    // ---- Static file serving ------------------------------------------------
    // Set the directory served as static files at the given URL mount point.
    // Default: public_path("public") is called automatically in run() if the
    // directory exists, so files in public/ are served at /.
    void public_path(std::string dir, std::string mount = "/");

    // ---- Named middleware groups --------------------------------------------
    // Define a named group of middleware (e.g. "web", "api").
    // Middleware are applied in registration order when the group is used.
    void middleware_group(std::string name, std::vector<Middleware> middlewares);

    // Register a route group with a named middleware group applied.
    // The group's middleware run before any route-level middleware.
    void group(std::string name, std::string prefix,
               std::function<void(RouteGroup &)> callback);

    // ---- Convenience shorthand routes --------------------------------------

    // Route::view() — registers a GET route that renders a Blade template.
    // Additional data may be passed as template variables.
    void view(std::string path, std::string template_name,
              view::TemplateMap data = {}) {
        get(std::move(path),
            [t = std::move(template_name), d = std::move(data)](const Request &) {
                view::Engine engine("resources/views");
                auto html = engine.render(t, d);
                return Response{html, 200, "text/html; charset=utf-8", {}};
            });
    }

    // Route::redirect() — registers a GET route that sends a redirect response.
    // status defaults to 302 (Found); use 301 for permanent redirects.
    void redirect(std::string path, std::string target, int status = 302) {
        get(std::move(path), [t = std::move(target), status](const Request &) {
            return Response{"", status, "text/plain", {{"Location", t}}};
        });
    }

    // Route::permanent_redirect() — 301 redirect shorthand.
    void permanent_redirect(std::string path, std::string target) {
        redirect(std::move(path), std::move(target), 301);
    }

    // Route::fallback() — handler invoked when no other route matches (custom 404).
    void fallback(Handler handler);

    // Route::any() — registers the route for GET, POST, PUT, PATCH, DELETE.
    void any(std::string path, Handler handler) {
        get(path, handler); post(path, handler);
        put(path, handler); patch(path, handler); delete_(path, handler);
    }
    void any(std::string path, ScopedHandler handler) {
        get(path, handler); post(path, handler);
        put(path, handler); patch(path, handler); delete_(path, handler);
    }

    // Route::match() — registers the route for each named method.
    // Accepted method strings: "GET", "POST", "PUT", "PATCH", "DELETE" (case-insensitive).
    void match(std::vector<std::string> methods, std::string path, Handler handler) {
        for (auto m : methods) {
            for (auto &c : m) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if      (m == "GET")    get(path, handler);
            else if (m == "POST")   post(path, handler);
            else if (m == "PUT")    put(path, handler);
            else if (m == "PATCH")  patch(path, handler);
            else if (m == "DELETE") delete_(path, handler);
        }
    }
    void match(std::vector<std::string> methods, std::string path, ScopedHandler handler) {
        for (auto m : methods) {
            for (auto &c : m) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if      (m == "GET")    get(path, handler);
            else if (m == "POST")   post(path, handler);
            else if (m == "PUT")    put(path, handler);
            else if (m == "PATCH")  patch(path, handler);
            else if (m == "DELETE") delete_(path, handler);
        }
    }

  private:
    friend class RouteGroup;
    bool needs_provider(const std::type_info &type) const;
    void add_provider(const std::type_info &type, std::unique_ptr<ServiceProvider> provider);
    void add_command(std::unique_ptr<console::Command> cmd);
    void add_route(std::string method, std::string path, ScopedHandler handler,
                   std::vector<Middleware> route_mw = {}, int extra_mw_count = 0,
                   std::string route_name = {});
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

    // ---- Controller member-function overloads for all verbs ----------------
#define CARAMEL_GRP_CTRL_VERB_(verb)                                                  \
    template <class C>                                                                 \
    void verb(std::string path, Response (C::*action)(const Request &)) {             \
        if (!action) throw std::invalid_argument("action must not be null");           \
        verb(std::move(path), ScopedHandler([action](const Request &req, Container &sc) { \
            return (sc.make<C>().get()->*action)(req);                                \
        }));                                                                           \
    }                                                                                  \
    template <class C>                                                                 \
    void verb(std::string path, Response (C::*action)(const Request &) const) {       \
        if (!action) throw std::invalid_argument("action must not be null");           \
        verb(std::move(path), ScopedHandler([action](const Request &req, Container &sc) { \
            return (sc.make<C>().get()->*action)(req);                                \
        }));                                                                           \
    }

    CARAMEL_GRP_CTRL_VERB_(get)
    CARAMEL_GRP_CTRL_VERB_(post)
    CARAMEL_GRP_CTRL_VERB_(put)
    CARAMEL_GRP_CTRL_VERB_(patch)
    CARAMEL_GRP_CTRL_VERB_(delete_)
#undef CARAMEL_GRP_CTRL_VERB_

    // ---- resource<C>(name) — registers all 7 RESTful routes ----------------
    template <class C>
    void resource(std::string name) {
        if (!name.starts_with('/')) name = '/' + name;
        std::string param = ":" + detail::route_singular(name) + "_id";
        if constexpr (requires(C &c, const Request &r) {
                          { c.index(r) } -> std::convertible_to<Response>;
                      })
            get(name, &C::index);
        if constexpr (requires(C &c, const Request &r) {
                          { c.create(r) } -> std::convertible_to<Response>;
                      })
            get(name + "/create", &C::create);
        if constexpr (requires(C &c, const Request &r) {
                          { c.store(r) } -> std::convertible_to<Response>;
                      })
            post(name, &C::store);
        if constexpr (requires(C &c, const Request &r) {
                          { c.show(r) } -> std::convertible_to<Response>;
                      })
            get(name + "/" + param, &C::show);
        if constexpr (requires(C &c, const Request &r) {
                          { c.edit(r) } -> std::convertible_to<Response>;
                      })
            get(name + "/" + param + "/edit", &C::edit);
        if constexpr (requires(C &c, const Request &r) {
                          { c.update(r) } -> std::convertible_to<Response>;
                      }) {
            put(name + "/" + param, &C::update);
            patch(name + "/" + param, &C::update);
        }
        if constexpr (requires(C &c, const Request &r) {
                          { c.destroy(r) } -> std::convertible_to<Response>;
                      })
            delete_(name + "/" + param, &C::destroy);
    }

    // ---- Model-binding overloads -------------------------------------------
#define CARAMEL_GRP_MODEL_VERB_(verb)                                                      \
    template <class C, DatabaseModel M>                                                     \
    void verb(std::string path, Response (C::*action)(const Request &, M)) {               \
        if (!action) throw std::invalid_argument("action must not be null");                \
        auto param = detail::last_route_param(path);                                        \
        verb(std::move(path), ScopedHandler([action, param](const Request &req, Container &sc) { \
            auto conn = sc.make<db::Connection>();                                          \
            int64_t id = std::stoll(req.param(param));                                     \
            auto model = M::find(*conn, id);                                                \
            if (!model) return Response{"Not Found", 404, "text/plain", {}};               \
            return (sc.make<C>().get()->*action)(req, *model);                             \
        }));                                                                                \
    }                                                                                       \
    template <class C, DatabaseModel M>                                                     \
    void verb(std::string path, Response (C::*action)(const Request &, const M &)) {       \
        if (!action) throw std::invalid_argument("action must not be null");                \
        auto param = detail::last_route_param(path);                                        \
        verb(std::move(path), ScopedHandler([action, param](const Request &req, Container &sc) { \
            auto conn = sc.make<db::Connection>();                                          \
            int64_t id = std::stoll(req.param(param));                                     \
            auto model = M::find(*conn, id);                                                \
            if (!model) return Response{"Not Found", 404, "text/plain", {}};               \
            return (sc.make<C>().get()->*action)(req, *model);                             \
        }));                                                                                \
    }

    CARAMEL_GRP_MODEL_VERB_(get)
    CARAMEL_GRP_MODEL_VERB_(post)
    CARAMEL_GRP_MODEL_VERB_(put)
    CARAMEL_GRP_MODEL_VERB_(patch)
    CARAMEL_GRP_MODEL_VERB_(delete_)
#undef CARAMEL_GRP_MODEL_VERB_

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
