#pragma once
// caramel/console/schedule.hpp
// Laravel-compatible task scheduler.
//
// Usage (in a service provider or kernel):
//
//   Schedule schedule;
//   schedule.call([]{ std::cout << "tick\n"; })
//           .every_minute()
//           .description("heartbeat");
//
//   schedule.command("emails:send --force")
//           .daily_at("09:00")
//           .on_one_server()
//           .description("Send daily digest");
//
//   // Run due events (call from caramel schedule:run):
//   schedule.run();
//
// CronExpression: parses standard 5-field cron (min hour dom month dow).
// Event: holds a task (callable or shell command) and its frequency.
// Schedule: event registry + runner.
//
// Clock abstraction allows deterministic unit testing.

#include <array>
#include <chrono>
#include <cstring>
#include <ctime>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::console {

// ---------------------------------------------------------------------------
// Minimal cron expression parser (5 fields: min hour dom month dow)
// Supports: * / , - and plain numbers.
// ---------------------------------------------------------------------------
struct CronExpression {
    // Returns true if the given broken-down time matches the expression.
    bool matches(const std::tm &t) const {
        return field_matches(minutes_, t.tm_min,  0, 59)
            && field_matches(hours_,   t.tm_hour, 0, 23)
            && field_matches(dom_,     t.tm_mday, 1, 31)
            && field_matches(months_,  t.tm_mon + 1, 1, 12)
            && field_matches(dow_,     t.tm_wday, 0, 6);
    }

    static CronExpression parse(const std::string &expr) {
        // Split on whitespace
        std::vector<std::string> fields;
        std::string cur;
        for (char c : expr) {
            if (c == ' ' || c == '\t') {
                if (!cur.empty()) { fields.push_back(cur); cur.clear(); }
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) fields.push_back(cur);

        if (fields.size() != 5)
            throw std::invalid_argument("Cron expression must have 5 fields: " + expr);

        CronExpression ce;
        ce.minutes_ = parse_field<60>(fields[0], 0, 59);
        ce.hours_   = parse_field<24>(fields[1], 0, 23);
        ce.dom_     = parse_field<32>(fields[2], 1, 31);
        ce.months_  = parse_field<13>(fields[3], 1, 12);
        ce.dow_     = parse_field<7>(fields[4], 0, 6);
        return ce;
    }

    std::string expression; // the original string

private:
    // Bitfield representation: bit i = value i is allowed.
    // dow: 0=Sun … 6=Sat; months: 1–12; dom: 1–31; hours: 0–23; minutes: 0–59.
    std::array<bool, 60> minutes_{};
    std::array<bool, 24> hours_{};
    std::array<bool, 32> dom_{};
    std::array<bool, 13> months_{};
    std::array<bool, 7>  dow_{};

    template <std::size_t N>
    static std::array<bool, N> parse_field(const std::string &f, int lo, int hi) {
        std::array<bool, N> result{};
        // Handle comma-separated parts
        std::vector<std::string> parts;
        {
            std::string cur;
            for (char c : f) {
                if (c == ',') { parts.push_back(cur); cur.clear(); }
                else cur += c;
            }
            parts.push_back(cur);
        }
        for (auto &part : parts) {
            if (part == "*") {
                for (int v = lo; v <= hi; ++v) result[v] = true;
            } else if (part.find('/') != std::string::npos) {
                // */step or start/step
                auto slash = part.find('/');
                std::string base = part.substr(0, slash);
                int step = std::stoi(part.substr(slash + 1));
                int start = (base == "*") ? lo : std::stoi(base);
                for (int v = start; v <= hi; v += step) result[v] = true;
            } else if (part.find('-') != std::string::npos) {
                auto dash = part.find('-');
                int from = std::stoi(part.substr(0, dash));
                int to   = std::stoi(part.substr(dash + 1));
                for (int v = from; v <= to; ++v) result[v] = true;
            } else {
                int v = std::stoi(part);
                result[v] = true;
            }
        }
        return result;
    }

    template <std::size_t N>
    static bool field_matches(const std::array<bool, N> &arr, int val, int lo, int hi) {
        if (val < lo || val > hi) return false;
        return arr[val];
    }
};

// ---------------------------------------------------------------------------
// Clock abstraction for testability
// ---------------------------------------------------------------------------
struct SystemClock {
    static std::tm now_local() {
        auto t = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        return tm;
    }
};

struct FixedClock {
    std::tm fixed;
    std::tm now_local() const { return fixed; }
};

// ---------------------------------------------------------------------------
// Event — a scheduled task with its timing and configuration
// ---------------------------------------------------------------------------
class Event {
public:
    using Task = std::function<void()>;

    explicit Event(Task task) : task_(std::move(task)) {}

    // ---- frequency helpers (map to cron expressions) ----

    Event &cron(const std::string &expr) {
        cron_ = CronExpression::parse(expr);
        cron_->expression = expr;
        return *this;
    }

    Event &every_minute()     { return cron("* * * * *"); }
    Event &every_two_minutes()  { return cron("*/2 * * * *"); }
    Event &every_five_minutes() { return cron("*/5 * * * *"); }
    Event &every_ten_minutes()  { return cron("*/10 * * * *"); }
    Event &every_fifteen_minutes() { return cron("*/15 * * * *"); }
    Event &every_thirty_minutes()  { return cron("*/30 * * * *"); }
    Event &hourly()           { return cron("0 * * * *"); }
    Event &hourly_at(int min) {
        return cron(std::to_string(min) + " * * * *");
    }
    Event &daily()            { return cron("0 0 * * *"); }
    Event &daily_at(const std::string &hhmm) {
        // "HH:MM"
        auto colon = hhmm.find(':');
        std::string h = hhmm.substr(0, colon);
        std::string m = hhmm.substr(colon + 1);
        return cron(m + " " + h + " * * *");
    }
    Event &twice_daily(int h1, int h2) {
        return cron("0 " + std::to_string(h1) + "," + std::to_string(h2) + " * * *");
    }
    Event &weekly()           { return cron("0 0 * * 0"); }
    Event &weekly_on(int dow, const std::string &hhmm = "00:00") {
        auto colon = hhmm.find(':');
        std::string h = hhmm.substr(0, colon);
        std::string m = hhmm.substr(colon + 1);
        return cron(m + " " + h + " * * " + std::to_string(dow));
    }
    Event &monthly()          { return cron("0 0 1 * *"); }
    Event &monthly_on(int day, const std::string &hhmm = "00:00") {
        auto colon = hhmm.find(':');
        std::string h = hhmm.substr(0, colon);
        std::string m = hhmm.substr(colon + 1);
        return cron(m + " " + h + " " + std::to_string(day) + " * *");
    }
    Event &quarterly()        { return cron("0 0 1 1,4,7,10 *"); }
    Event &yearly()           { return cron("0 0 1 1 *"); }
    Event &yearly_on(int month, int day, const std::string &hhmm = "00:00") {
        auto colon = hhmm.find(':');
        std::string h = hhmm.substr(0, colon);
        std::string m = hhmm.substr(colon + 1);
        return cron(m + " " + h + " " + std::to_string(day) + " " +
                    std::to_string(month) + " *");
    }

    // Weekday helpers
    Event &sundays()    { return weekly_on(0); }
    Event &mondays()    { return weekly_on(1); }
    Event &tuesdays()   { return weekly_on(2); }
    Event &wednesdays() { return weekly_on(3); }
    Event &thursdays()  { return weekly_on(4); }
    Event &fridays()    { return weekly_on(5); }
    Event &saturdays()  { return weekly_on(6); }
    Event &weekdays() { return cron("0 0 * * 1-5"); }
    Event &weekends() { return cron("0 0 * * 0,6"); }

    // ---- metadata / constraints ----

    Event &description(std::string desc) { description_ = std::move(desc); return *this; }
    Event &name(std::string n)            { name_ = std::move(n); return *this; }
    Event &environments(std::vector<std::string> envs) { environments_ = std::move(envs); return *this; }
    Event &on_one_server()   { on_one_server_ = true; return *this; }
    Event &run_in_background() { background_ = true; return *this; }

    // when() filter — event only runs if predicate returns true
    Event &when(std::function<bool()> condition) {
        conditions_.push_back(std::move(condition));
        return *this;
    }
    Event &skip(std::function<bool()> condition) {
        return when([condition = std::move(condition)]{ return !condition(); });
    }

    // ---- query ----

    bool is_due(const std::tm &t) const {
        if (!cron_.has_value()) return false;
        if (!cron_->matches(t)) return false;
        for (auto &c : conditions_)
            if (!c()) return false;
        return true;
    }

    void run() const { task_(); }

    const std::string &get_description() const { return description_; }
    const std::string &get_name()        const { return name_; }
    const std::optional<CronExpression> &get_cron() const { return cron_; }

private:
    Task task_;
    std::optional<CronExpression> cron_;
    std::string description_;
    std::string name_;
    std::vector<std::string> environments_;
    bool on_one_server_ = false;
    bool background_    = false;
    std::vector<std::function<bool()>> conditions_;
};

// ---------------------------------------------------------------------------
// Schedule — event registry + runner
// ---------------------------------------------------------------------------
class Schedule {
public:
    // Register a callable task
    Event &call(std::function<void()> fn) {
        events_.emplace_back(std::move(fn));
        return events_.back();
    }

    // Register a shell command string as a task
    Event &command(const std::string &cmd) {
        std::string captured = cmd;
        return call([captured]{ std::system(captured.c_str()); });  // NOLINT
    }

    // Run all due events against the given time (default: local now)
    template <typename Clock = SystemClock>
    int run(Clock clock = {}) {
        auto t = clock.now_local();
        int ran = 0;
        for (auto &ev : events_) {
            if (ev.is_due(t)) {
                ev.run();
                ++ran;
            }
        }
        return ran;
    }

    // Run against a specific std::tm (useful in tests)
    int run_at(const std::tm &t) {
        int ran = 0;
        for (auto &ev : events_) {
            if (ev.is_due(t)) {
                ev.run();
                ++ran;
            }
        }
        return ran;
    }

    // List all registered events (for schedule:list command)
    const std::vector<Event> &events() const { return events_; }

    std::size_t count() const { return events_.size(); }

private:
    std::vector<Event> events_;
};

} // namespace caramel::console
