#pragma once
// caramel/session/session_manager.hpp — session drivers and factory

#include "session.hpp"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace caramel {

// ---------------------------------------------------------------------------
// Shared encoding: key=percent_escaped_value lines
// ---------------------------------------------------------------------------
namespace detail {

inline std::string session_escape(const std::string &s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == '%') { out += "%25"; }
        else if (c == '=') { out += "%3D"; }
        else if (c == '\n') { out += "%0A"; }
        else { out += static_cast<char>(c); }
    }
    return out;
}

inline std::string session_unescape(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hd = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return -1;
            };
            int hi = hd(s[i+1]), lo = hd(s[i+2]);
            if (hi >= 0 && lo >= 0) {
                out += static_cast<char>((hi << 4) | lo);
                i += 2; continue;
            }
        }
        out += s[i];
    }
    return out;
}

inline std::string session_encode(
    const std::unordered_map<std::string, std::string> &data) {
    std::string out;
    for (const auto &[k, v] : data)
        out += session_escape(k) + "=" + session_escape(v) + "\n";
    return out;
}

inline std::unordered_map<std::string, std::string>
session_decode(const std::string &raw) {
    std::unordered_map<std::string, std::string> out;
    std::istringstream ss(raw);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.empty()) continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        out[session_unescape(line.substr(0, eq))] =
            session_unescape(line.substr(eq + 1));
    }
    return out;
}

} // namespace detail

// ---------------------------------------------------------------------------
// ArrayDriver — in-memory (useful for testing; lost between processes)
// ---------------------------------------------------------------------------
class ArrayDriver : public SessionDriver {
public:
    std::unordered_map<std::string, std::string> read(const std::string &id) override {
        std::lock_guard lock(mu_);
        auto it = store_.find(id);
        if (it == store_.end()) return {};
        return detail::session_decode(it->second);
    }

    void write(const std::string &id,
               const std::unordered_map<std::string, std::string> &data) override {
        std::lock_guard lock(mu_);
        store_[id] = detail::session_encode(data);
    }

    void destroy(const std::string &id) override {
        std::lock_guard lock(mu_);
        store_.erase(id);
    }

    bool exists(const std::string &id) {
        std::lock_guard lock(mu_);
        return store_.count(id) > 0;
    }

private:
    std::mutex mu_;
    std::unordered_map<std::string, std::string> store_;
};

// ---------------------------------------------------------------------------
// FileDriver — file-based sessions in a configurable directory
// ---------------------------------------------------------------------------
class FileDriver : public SessionDriver {
public:
    explicit FileDriver(std::filesystem::path dir) : dir_(std::move(dir)) {
        std::filesystem::create_directories(dir_);
    }

    std::unordered_map<std::string, std::string> read(const std::string &id) override {
        validate_id(id);
        std::ifstream f(dir_ / id);
        if (!f) return {};
        std::string raw((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        return detail::session_decode(raw);
    }

    void write(const std::string &id,
               const std::unordered_map<std::string, std::string> &data) override {
        validate_id(id);
        auto path = dir_ / id;
        auto tmp  = path; tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::trunc);
            if (!f) throw SessionException("Cannot write session file: " + tmp.string());
            f << detail::session_encode(data);
        }
        std::filesystem::rename(tmp, path);
    }

    void destroy(const std::string &id) override {
        validate_id(id);
        std::filesystem::remove(dir_ / id);
    }

private:
    std::filesystem::path dir_;

    static void validate_id(const std::string &id) {
        if (id.empty() || id.size() > 128)
            throw SessionException("Session ID length invalid");
        for (char c : id)
            if (!std::isalnum(static_cast<unsigned char>(c)))
                throw SessionException("Invalid session ID character: " + std::string{c});
    }
};

// ---------------------------------------------------------------------------
// SessionManager — creates sessions from a chosen driver
// ---------------------------------------------------------------------------
class SessionManager {
public:
    static SessionManager with_array() {
        return SessionManager{std::make_unique<ArrayDriver>()};
    }

    static SessionManager with_files(const std::filesystem::path &dir) {
        return SessionManager{std::make_unique<FileDriver>(dir)};
    }

    // Resume a session by known ID (from cookie)
    Session start(const std::string &id) { return Session{id, *driver_}; }

    // Create a brand-new session
    Session create() { return Session{Session::generate_id(), *driver_}; }

    // Remove session data
    void destroy(const std::string &id) { driver_->destroy(id); }

    SessionDriver &driver() { return *driver_; }

private:
    explicit SessionManager(std::unique_ptr<SessionDriver> d) : driver_(std::move(d)) {}
    std::unique_ptr<SessionDriver> driver_;
};

} // namespace caramel
