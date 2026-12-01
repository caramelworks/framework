#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <caramel/http.hpp>

namespace caramel::foundation {

// Data stored in the maintenance-mode file.
struct MaintenanceData {
    std::string message = "Be right back.";
    int retry = 0;    // Retry-After seconds (0 = omit header)
    int refresh = 0;  // Refresh seconds (0 = omit header)
    int64_t time = 0; // Unix timestamp when maintenance began
};

namespace detail {
// Minimal JSON escaping for string values.
inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        if (c == '"')       out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else                out += static_cast<char>(c);
    }
    return out;
}

// Very small JSON value extractor — only handles the flat objects we write.
inline std::string json_string_field(const std::string& json, const std::string& key) {
    auto k = "\"" + key + "\":\"";
    auto pos = json.find(k);
    if (pos == std::string::npos) return {};
    pos += k.size();
    std::string val;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            char c = json[++pos];
            if (c == '"')  val += '"';
            else if (c == '\\') val += '\\';
            else if (c == 'n')  val += '\n';
            else if (c == 'r')  val += '\r';
            else if (c == 't')  val += '\t';
            else { val += '\\'; val += c; }
        } else {
            val += json[pos];
        }
        ++pos;
    }
    return val;
}

inline int64_t json_int_field(const std::string& json, const std::string& key) {
    auto k = "\"" + key + "\":";
    auto pos = json.find(k);
    if (pos == std::string::npos) return 0;
    pos += k.size();
    while (pos < json.size() && json[pos] == ' ') ++pos;
    bool neg = pos < json.size() && json[pos] == '-';
    if (neg) ++pos;
    int64_t v = 0;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9')
        v = v * 10 + (json[pos++] - '0');
    return neg ? -v : v;
}
} // namespace detail

// Write maintenance data to `path` as a JSON file.
inline void create_maintenance_file(const std::filesystem::path& path,
                                     const MaintenanceData& data = {}) {
    namespace fs = std::filesystem;
    fs::create_directories(path.parent_path());
    int64_t ts = data.time != 0 ? data.time
        : std::chrono::duration_cast<std::chrono::seconds>(
              std::chrono::system_clock::now().time_since_epoch()).count();
    std::ofstream out(path);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "{\"message\":\"" << detail::json_escape(data.message) << "\","
        << "\"retry\":" << data.retry << ","
        << "\"refresh\":" << data.refresh << ","
        << "\"time\":" << ts << "}";
}

// Remove the maintenance file (put the site back up).
inline void remove_maintenance_file(const std::filesystem::path& path) {
    std::filesystem::remove(path);
}

// Read maintenance data from `path`; returns nullopt if the file does not exist.
inline std::optional<MaintenanceData> get_maintenance_data(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return std::nullopt;
    std::ifstream in(path);
    if (!in) return std::nullopt;
    std::string json{std::istreambuf_iterator<char>(in), {}};
    MaintenanceData d;
    d.message = detail::json_string_field(json, "message");
    if (d.message.empty()) d.message = "Be right back.";
    d.retry   = static_cast<int>(detail::json_int_field(json, "retry"));
    d.refresh = static_cast<int>(detail::json_int_field(json, "refresh"));
    d.time    = detail::json_int_field(json, "time");
    return d;
}

// Returns true if the maintenance file exists.
inline bool is_down_for_maintenance(const std::filesystem::path& path) {
    return std::filesystem::exists(path);
}

// Middleware that returns HTTP 503 when the site is in maintenance mode.
// Construct with the path to the maintenance file (e.g. storage/framework/down).
//
// Usage:
//   app.use(caramel::foundation::MaintenanceModeMiddleware{"storage/framework/down"});
class MaintenanceModeMiddleware {
  public:
    explicit MaintenanceModeMiddleware(std::filesystem::path down_file)
        : down_file_(std::move(down_file)) {}

    Response operator()(const Request& req, Application::Next next) const {
        auto data = get_maintenance_data(down_file_);
        if (!data) return next();
        Response resp;
        resp.status = 503;
        resp.content_type = "application/json";
        std::string body = "{\"message\":\"" +
            detail::json_escape(data->message) + "\"";
        if (data->retry > 0)
            body += ",\"retry\":" + std::to_string(data->retry);
        body += "}";
        resp.body = std::move(body);
        if (data->retry > 0)
            resp.headers["Retry-After"] = std::to_string(data->retry);
        if (data->refresh > 0)
            resp.headers["Refresh"] = std::to_string(data->refresh);
        return resp;
    }

  private:
    std::filesystem::path down_file_;
};

} // namespace caramel::foundation
