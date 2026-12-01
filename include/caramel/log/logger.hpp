#pragma once
// caramel/log/logger.hpp — structured logging with channels, levels and sinks
//
// API surface:
//   Log::debug/info/notice/warning/error/critical/alert/emergency(message)
//   Log::context(map)         — bind key-value pairs to all subsequent records
//   Log::with_context(map)    — returns logger copy with extra context (not global)
//   Log::channel(name)        — switch to a named channel
//   Log::stack(names)         — write to multiple channels at once
//   Log::flush()              — flush all sink buffers
//
//   Sink types: StderrSink, FileSink, NullSink (testing)
//   LogManager: register channels, default channel, global instance

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel::log {

// ---------------------------------------------------------------------------
// Level
// ---------------------------------------------------------------------------
enum class Level : int {
    Debug     = 0,
    Info      = 1,
    Notice    = 2,
    Warning   = 3,
    Error     = 4,
    Critical  = 5,
    Alert     = 6,
    Emergency = 7,
};

inline const char *level_name(Level l) {
    switch (l) {
    case Level::Debug:     return "DEBUG";
    case Level::Info:      return "INFO";
    case Level::Notice:    return "NOTICE";
    case Level::Warning:   return "WARNING";
    case Level::Error:     return "ERROR";
    case Level::Critical:  return "CRITICAL";
    case Level::Alert:     return "ALERT";
    case Level::Emergency: return "EMERGENCY";
    }
    return "UNKNOWN";
}

// ---------------------------------------------------------------------------
// LogRecord — a single log entry
// ---------------------------------------------------------------------------
struct LogRecord {
    Level                                        level;
    std::string                                  message;
    std::string                                  channel;
    std::chrono::system_clock::time_point        timestamp;
    std::unordered_map<std::string, std::string> context;
};

// ---------------------------------------------------------------------------
// Sink interface
// ---------------------------------------------------------------------------
struct Sink {
    virtual ~Sink() = default;
    virtual void write(const LogRecord &record) = 0;
    virtual void flush() {}
};

// ---------------------------------------------------------------------------
// Formatter — formats a LogRecord into a string
// ---------------------------------------------------------------------------
namespace detail {

inline std::string format_record(const LogRecord &r) {
    // ISO 8601 timestamp
    auto t  = std::chrono::system_clock::to_time_t(r.timestamp);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", std::gmtime(&t));

    std::ostringstream ss;
    ss << "[" << buf << "] ";
    ss << r.channel << "." << level_name(r.level) << ": ";
    ss << r.message;
    if (!r.context.empty()) {
        ss << " {";
        bool first = true;
        for (const auto &[k, v] : r.context) {
            if (!first) ss << ", ";
            ss << k << "=" << v;
            first = false;
        }
        ss << "}";
    }
    ss << "\n";
    return ss.str();
}

} // namespace detail

// ---------------------------------------------------------------------------
// StderrSink — writes to stderr, thread-safe
// ---------------------------------------------------------------------------
class StderrSink : public Sink {
public:
    void write(const LogRecord &r) override {
        std::lock_guard lock(mu_);
        std::fputs(detail::format_record(r).c_str(), stderr);
    }
    void flush() override { std::fflush(stderr); }
private:
    std::mutex mu_;
};

// ---------------------------------------------------------------------------
// FileSink — appends to a file, thread-safe
// ---------------------------------------------------------------------------
class FileSink : public Sink {
public:
    explicit FileSink(std::filesystem::path path) : path_(std::move(path)) {
        file_.open(path_, std::ios::app | std::ios::binary);
        if (!file_) throw std::runtime_error("Cannot open log file: " + path_.string());
    }

    void write(const LogRecord &r) override {
        std::lock_guard lock(mu_);
        file_ << detail::format_record(r);
    }

    void flush() override {
        std::lock_guard lock(mu_);
        file_.flush();
    }

private:
    std::filesystem::path path_;
    std::ofstream         file_;
    std::mutex            mu_;
};

// ---------------------------------------------------------------------------
// NullSink — discards all records (for testing)
// ---------------------------------------------------------------------------
class NullSink : public Sink {
public:
    void write(const LogRecord &) override {}
};

// ---------------------------------------------------------------------------
// MemorySink — captures records for inspection in tests
// ---------------------------------------------------------------------------
class MemorySink : public Sink {
public:
    void write(const LogRecord &r) override {
        std::lock_guard lock(mu_);
        records_.push_back(r);
    }

    std::vector<LogRecord> records() const {
        std::lock_guard lock(mu_);
        return records_;
    }

    void clear() {
        std::lock_guard lock(mu_);
        records_.clear();
    }

    bool has_level(Level l) const {
        std::lock_guard lock(mu_);
        for (const auto &r : records_) if (r.level == l) return true;
        return false;
    }

    bool has_message(const std::string &msg) const {
        std::lock_guard lock(mu_);
        for (const auto &r : records_) if (r.message == msg) return true;
        return false;
    }

private:
    mutable std::mutex     mu_;
    std::vector<LogRecord> records_;
};

// ---------------------------------------------------------------------------
// Channel — a named logger with a minimum level and a set of sinks
// ---------------------------------------------------------------------------
class Channel {
public:
    explicit Channel(std::string name, Level min_level = Level::Debug)
        : name_(std::move(name)), min_level_(min_level) {}

    Channel &add_sink(std::shared_ptr<Sink> sink) {
        sinks_.push_back(std::move(sink));
        return *this;
    }

    Channel &min_level(Level l) { min_level_ = l; return *this; }
    Level    min_level() const  { return min_level_; }
    const std::string &name() const { return name_; }

    void write(const LogRecord &r) {
        if (r.level < min_level_) return;
        for (auto &s : sinks_) s->write(r);
    }

    void flush() {
        for (auto &s : sinks_) s->flush();
    }

private:
    std::string                        name_;
    Level                              min_level_;
    std::vector<std::shared_ptr<Sink>> sinks_;
};

// ---------------------------------------------------------------------------
// Logger — writes to one or more channels, carries context
// ---------------------------------------------------------------------------
class Logger {
public:
    explicit Logger(std::vector<std::shared_ptr<Channel>> channels,
                    std::unordered_map<std::string, std::string> context = {})
        : channels_(std::move(channels)), context_(std::move(context)) {}

    // Logging methods
    void debug    (const std::string &m) { log(Level::Debug,     m); }
    void info     (const std::string &m) { log(Level::Info,      m); }
    void notice   (const std::string &m) { log(Level::Notice,    m); }
    void warning  (const std::string &m) { log(Level::Warning,   m); }
    void error    (const std::string &m) { log(Level::Error,     m); }
    void critical (const std::string &m) { log(Level::Critical,  m); }
    void alert    (const std::string &m) { log(Level::Alert,     m); }
    void emergency(const std::string &m) { log(Level::Emergency, m); }

    // Add context key-value pairs (mutates this logger)
    Logger &context(const std::unordered_map<std::string, std::string> &ctx) {
        for (const auto &[k, v] : ctx) context_[k] = v;
        return *this;
    }

    // Returns a new Logger with extra context (doesn't mutate this one)
    Logger with_context(const std::unordered_map<std::string, std::string> &ctx) const {
        auto merged = context_;
        for (const auto &[k, v] : ctx) merged[k] = v;
        return Logger(channels_, std::move(merged));
    }

    void flush() {
        for (auto &ch : channels_) ch->flush();
    }

    void log(Level level, const std::string &message) {
        std::string ch_name = channels_.empty() ? "default" : channels_.front()->name();
        LogRecord r{
            level, message, ch_name,
            std::chrono::system_clock::now(),
            context_
        };
        for (auto &ch : channels_) ch->write(r);
    }

private:
    std::vector<std::shared_ptr<Channel>>        channels_;
    std::unordered_map<std::string, std::string> context_;
};

// ---------------------------------------------------------------------------
// LogManager — registry of channels; produces Logger instances
// ---------------------------------------------------------------------------
class LogManager {
public:
    // Register a channel (overwrite if exists)
    Channel &channel(const std::string &name) {
        auto it = channels_.find(name);
        if (it != channels_.end()) return *it->second;
        auto ch = std::make_shared<Channel>(name);
        channels_[name] = ch;
        return *ch;
    }

    // Set the default channel name
    void set_default(const std::string &name) { default_ = name; }
    const std::string &default_channel() const { return default_; }

    // Returns a Logger writing to a single named channel (created if absent)
    Logger driver(const std::string &name) {
        auto &ch = channel(name);
        return Logger{{channels_[name]}};
    }

    // Returns a Logger writing to the default channel
    Logger logger() {
        return driver(default_);
    }

    // Returns a Logger writing to a stack of channels
    Logger stack(const std::vector<std::string> &names) {
        std::vector<std::shared_ptr<Channel>> chans;
        for (const auto &n : names) {
            channel(n); // create if absent
            chans.push_back(channels_[n]);
        }
        return Logger{std::move(chans)};
    }

    void flush() {
        for (auto &[n, ch] : channels_) ch->flush();
    }

private:
    std::unordered_map<std::string, std::shared_ptr<Channel>> channels_;
    std::string default_ = "default";
};

// ---------------------------------------------------------------------------
// Global Log facade
// ---------------------------------------------------------------------------
class Log {
public:
    static LogManager &manager() {
        static LogManager inst;
        return inst;
    }

    static Logger channel(const std::string &name) { return manager().driver(name); }
    static Logger stack(const std::vector<std::string> &names) { return manager().stack(names); }

    static void debug    (const std::string &m) { manager().logger().debug(m);     }
    static void info     (const std::string &m) { manager().logger().info(m);      }
    static void notice   (const std::string &m) { manager().logger().notice(m);    }
    static void warning  (const std::string &m) { manager().logger().warning(m);   }
    static void error    (const std::string &m) { manager().logger().error(m);     }
    static void critical (const std::string &m) { manager().logger().critical(m);  }
    static void alert    (const std::string &m) { manager().logger().alert(m);     }
    static void emergency(const std::string &m) { manager().logger().emergency(m); }

    static void flush() { manager().flush(); }

    // Share context on the global default channel for subsequent calls on this instance
    static Logger with_context(const std::unordered_map<std::string, std::string> &ctx) {
        return manager().logger().with_context(ctx);
    }
};

} // namespace caramel::log
