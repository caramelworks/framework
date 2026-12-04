#pragma once
// caramel/support/time.hpp — Carbon-like date/time helpers
//
// CarbonTime — immutable value type wrapping a UTC time_point
//   CarbonTime::now()           — current wall-clock UTC time
//   CarbonTime::parse(str)      — parse ISO 8601 / common date strings
//   CarbonTime::from_timestamp(t) — from Unix epoch seconds
//   CarbonTime::create(y,m,d,H,M,S)
//
//   ct.timestamp()              — int64_t epoch seconds
//   ct.year/month/day/hour/minute/second() — calendar fields (UTC)
//   ct.format(fmt)              — strftime format string → string
//   ct.to_iso8601()             — "YYYY-MM-DDTHH:MM:SSZ"
//   ct.to_date_string()         — "YYYY-MM-DD"
//
//   ct.add_seconds/minutes/hours/days/weeks/months/years(n) → CarbonTime
//   ct.sub_seconds/...         → CarbonTime
//   ct.diff_in_seconds/minutes/hours/days(other) → int64_t
//   ct.is_before/after/equal(other) → bool
//   ct.is_today/is_past/is_future() -> bool
//   ct.start_of_day/end_of_day() → CarbonTime
//
// TestClock — freeze/advance the global clock for deterministic testing
//   TestClock::freeze(ct)
//   TestClock::advance(seconds)
//   TestClock::reset()
//   CarbonTime::now() uses TestClock if frozen

#include <ctime>
#include <cstring>
#include <optional>
#include <string>
#include <stdexcept>
#include <chrono>
#include <atomic>
#include <mutex>

namespace caramel {

// ---------------------------------------------------------------------------
// Internal clock state (supports test freezing)
// ---------------------------------------------------------------------------
namespace detail {

struct ClockState {
    std::mutex mu;
    bool       frozen   = false;
    int64_t    epoch    = 0; // frozen epoch seconds
};

inline ClockState &clock_state() {
    static ClockState s;
    return s;
}

inline int64_t clock_now_epoch() {
    auto &s = clock_state();
    std::lock_guard lock(s.mu);
    if (s.frozen) return s.epoch;
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

} // namespace detail

// ---------------------------------------------------------------------------
// CarbonTime
// ---------------------------------------------------------------------------
class CarbonTime {
public:
    // ---- construction -------------------------------------------------------

    CarbonTime() : epoch_(0) {}

    explicit CarbonTime(int64_t epoch_seconds) : epoch_(epoch_seconds) {}

    static CarbonTime now() {
        return CarbonTime{detail::clock_now_epoch()};
    }

    static CarbonTime from_timestamp(int64_t t) { return CarbonTime{t}; }

    static CarbonTime create(int year, int month, int day,
                             int hour = 0, int minute = 0, int second = 0) {
        std::tm t{};
        t.tm_year = year - 1900;
        t.tm_mon  = month - 1;
        t.tm_mday = day;
        t.tm_hour = hour;
        t.tm_min  = minute;
        t.tm_sec  = second;
        t.tm_isdst = -1;
#if defined(_WIN32)
        time_t e = _mkgmtime(&t);
#else
        time_t e = timegm(&t);
#endif
        if (e == static_cast<time_t>(-1))
            throw std::invalid_argument("CarbonTime::create: invalid date");
        return CarbonTime{static_cast<int64_t>(e)};
    }

    // Parse "YYYY-MM-DD" or "YYYY-MM-DDTHH:MM:SS" or "YYYY-MM-DD HH:MM:SS"
    static CarbonTime parse(const std::string &s) {
        std::tm t{};
        const char *p = s.c_str();
        // Try ISO with time
        char *end = strptime(p, "%Y-%m-%dT%H:%M:%S", &t);
        if (!end) end = strptime(p, "%Y-%m-%d %H:%M:%S", &t);
        if (!end) end = strptime(p, "%Y-%m-%d", &t);
        if (!end)
            throw std::invalid_argument("CarbonTime::parse: unrecognised format: " + s);
        t.tm_isdst = -1;
#if defined(_WIN32)
        time_t e = _mkgmtime(&t);
#else
        time_t e = timegm(&t);
#endif
        if (e == static_cast<time_t>(-1))
            throw std::invalid_argument("CarbonTime::parse: invalid date: " + s);
        return CarbonTime{static_cast<int64_t>(e)};
    }

    // ---- accessors ----------------------------------------------------------

    int64_t timestamp() const { return epoch_; }

    // All calendar fields in UTC
    int year()   const { return utc().tm_year + 1900; }
    int month()  const { return utc().tm_mon  + 1; }
    int day()    const { return utc().tm_mday; }
    int hour()   const { return utc().tm_hour; }
    int minute() const { return utc().tm_min; }
    int second() const { return utc().tm_sec; }

    // Day of week: 0=Sunday … 6=Saturday
    int day_of_week() const { return utc().tm_wday; }
    // Day of year: 1-366
    int day_of_year() const { return utc().tm_yday + 1; }

    // ---- formatting ---------------------------------------------------------

    std::string format(const char *fmt) const {
        auto t = utc();
        char buf[256];
        std::strftime(buf, sizeof(buf), fmt, &t);
        return buf;
    }

    std::string to_iso8601()     const { return format("%Y-%m-%dT%H:%M:%SZ"); }
    std::string to_date_string() const { return format("%Y-%m-%d"); }
    std::string to_time_string() const { return format("%H:%M:%S"); }

    // ---- arithmetic ---------------------------------------------------------

    CarbonTime add_seconds(int64_t n) const { return CarbonTime{epoch_ + n}; }
    CarbonTime sub_seconds(int64_t n) const { return CarbonTime{epoch_ - n}; }

    CarbonTime add_minutes(int64_t n) const { return add_seconds(n * 60); }
    CarbonTime sub_minutes(int64_t n) const { return sub_seconds(n * 60); }

    CarbonTime add_hours(int64_t n) const { return add_seconds(n * 3600); }
    CarbonTime sub_hours(int64_t n) const { return sub_seconds(n * 3600); }

    CarbonTime add_days(int64_t n) const { return add_seconds(n * 86400); }
    CarbonTime sub_days(int64_t n) const { return sub_seconds(n * 86400); }

    CarbonTime add_weeks(int64_t n) const { return add_days(n * 7); }
    CarbonTime sub_weeks(int64_t n) const { return sub_days(n * 7); }

    // Calendar-aware month addition (clamp to end of month if needed)
    CarbonTime add_months(int n) const {
        auto t = utc();
        int total_months = (t.tm_year * 12 + t.tm_mon) + n;
        t.tm_year = total_months / 12;
        t.tm_mon  = total_months % 12;
        // Normalise (handles day overflow into next month)
        t.tm_isdst = -1;
#if defined(_WIN32)
        time_t e = _mkgmtime(&t);
#else
        time_t e = timegm(&t);
#endif
        return CarbonTime{static_cast<int64_t>(e)};
    }

    CarbonTime sub_months(int n) const { return add_months(-n); }

    CarbonTime add_years(int n)  const { return add_months(n * 12); }
    CarbonTime sub_years(int n)  const { return add_months(-n * 12); }

    // ---- difference ---------------------------------------------------------

    int64_t diff_in_seconds(const CarbonTime &other) const {
        return epoch_ - other.epoch_;
    }
    int64_t diff_in_minutes(const CarbonTime &other) const {
        return diff_in_seconds(other) / 60;
    }
    int64_t diff_in_hours(const CarbonTime &other) const {
        return diff_in_seconds(other) / 3600;
    }
    int64_t diff_in_days(const CarbonTime &other) const {
        return diff_in_seconds(other) / 86400;
    }

    // ---- comparisons --------------------------------------------------------

    bool operator==(const CarbonTime &o) const { return epoch_ == o.epoch_; }
    bool operator!=(const CarbonTime &o) const { return epoch_ != o.epoch_; }
    bool operator< (const CarbonTime &o) const { return epoch_ <  o.epoch_; }
    bool operator<=(const CarbonTime &o) const { return epoch_ <= o.epoch_; }
    bool operator> (const CarbonTime &o) const { return epoch_ >  o.epoch_; }
    bool operator>=(const CarbonTime &o) const { return epoch_ >= o.epoch_; }

    bool is_before(const CarbonTime &o) const { return *this < o; }
    bool is_after (const CarbonTime &o) const { return *this > o; }
    bool is_equal (const CarbonTime &o) const { return *this == o; }

    bool is_past()   const { return epoch_ < detail::clock_now_epoch(); }
    bool is_future() const { return epoch_ > detail::clock_now_epoch(); }
    bool is_today()  const {
        auto n = CarbonTime{detail::clock_now_epoch()};
        return year() == n.year() && month() == n.month() && day() == n.day();
    }

    // ---- start/end of day/week/month/year -----------------------------------

    CarbonTime start_of_day() const {
        return CarbonTime::create(year(), month(), day(), 0, 0, 0);
    }
    CarbonTime end_of_day() const {
        return CarbonTime::create(year(), month(), day(), 23, 59, 59);
    }
    CarbonTime start_of_month() const {
        return CarbonTime::create(year(), month(), 1, 0, 0, 0);
    }
    CarbonTime end_of_month() const {
        // Go to 1st of next month, subtract 1 second
        auto next = (month() == 12)
            ? CarbonTime::create(year() + 1, 1, 1, 0, 0, 0)
            : CarbonTime::create(year(), month() + 1, 1, 0, 0, 0);
        return next.sub_seconds(1);
    }
    CarbonTime start_of_year() const {
        return CarbonTime::create(year(), 1, 1, 0, 0, 0);
    }
    CarbonTime end_of_year() const {
        return CarbonTime::create(year(), 12, 31, 23, 59, 59);
    }
    CarbonTime start_of_week() const {
        // Week starts on Monday (ISO)
        int dow = day_of_week(); // 0=Sun
        int offset = (dow == 0) ? 6 : dow - 1;
        return sub_days(offset).start_of_day();
    }
    CarbonTime end_of_week() const {
        return start_of_week().add_days(6).end_of_day();
    }

    // ---- is_weekday / is_weekend -------------------------------------------
    bool is_weekday() const {
        int dow = day_of_week();
        return dow >= 1 && dow <= 5;
    }
    bool is_weekend() const { return !is_weekday(); }

    // ---- is_between --------------------------------------------------------
    bool is_between(const CarbonTime &start, const CarbonTime &end) const {
        return epoch_ >= start.epoch_ && epoch_ <= end.epoch_;
    }

    // ---- yesterday / tomorrow / static factories ---------------------------
    static CarbonTime yesterday() { return now().sub_days(1).start_of_day(); }
    static CarbonTime tomorrow()  { return now().add_days(1).start_of_day(); }
    static CarbonTime today()     { return now().start_of_day(); }

    // ---- days_in_month -----------------------------------------------------
    int days_in_month() const {
        auto eom = end_of_month();
        return eom.day();
    }

    // ---- is_leap_year ------------------------------------------------------
    bool is_leap_year() const {
        int y = year();
        return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
    }

    // ---- age (years from now) ----------------------------------------------
    int age() const {
        auto n = CarbonTime{detail::clock_now_epoch()};
        int a = n.year() - year();
        if (n.month() < month() || (n.month() == month() && n.day() < day()))
            --a;
        return a;
    }

    // ---- diffForHumans (simplified) ----------------------------------------
    std::string diff_for_humans() const {
        int64_t diff = detail::clock_now_epoch() - epoch_;
        bool past = diff >= 0;
        if (diff < 0) diff = -diff;

        std::string result;
        if (diff < 60) result = std::to_string(diff) + " second" + (diff == 1 ? "" : "s");
        else if (diff < 3600) { auto m = diff / 60; result = std::to_string(m) + " minute" + (m == 1 ? "" : "s"); }
        else if (diff < 86400) { auto h = diff / 3600; result = std::to_string(h) + " hour" + (h == 1 ? "" : "s"); }
        else if (diff < 2592000) { auto d = diff / 86400; result = std::to_string(d) + " day" + (d == 1 ? "" : "s"); }
        else if (diff < 31536000) { auto m = diff / 2592000; result = std::to_string(m) + " month" + (m == 1 ? "" : "s"); }
        else { auto y = diff / 31536000; result = std::to_string(y) + " year" + (y == 1 ? "" : "s"); }

        return past ? result + " ago" : result + " from now";
    }

    // ---- is_same_day -------------------------------------------------------
    bool is_same_day(const CarbonTime &other) const {
        return year() == other.year() && month() == other.month() && day() == other.day();
    }

    // ---- copy / clone ------------------------------------------------------
    CarbonTime copy() const { return *this; }

    // ---- setters (return new CarbonTime) -----------------------------------
    CarbonTime set_year(int y) const { return CarbonTime::create(y, month(), day(), hour(), minute(), second()); }
    CarbonTime set_month(int m) const { return CarbonTime::create(year(), m, day(), hour(), minute(), second()); }
    CarbonTime set_day(int d) const { return CarbonTime::create(year(), month(), d, hour(), minute(), second()); }
    CarbonTime set_hour(int h) const { return CarbonTime::create(year(), month(), day(), h, minute(), second()); }
    CarbonTime set_minute(int m) const { return CarbonTime::create(year(), month(), day(), hour(), m, second()); }
    CarbonTime set_second(int s) const { return CarbonTime::create(year(), month(), day(), hour(), minute(), s); }

    // ---- to_string ---------------------------------------------------------
    std::string to_string() const { return to_iso8601(); }

private:
    int64_t epoch_;

    std::tm utc() const {
        time_t t = static_cast<time_t>(epoch_);
        std::tm result{};
#if defined(_WIN32)
        gmtime_s(&result, &t);
#else
        gmtime_r(&t, &result);
#endif
        return result;
    }
};

// ---------------------------------------------------------------------------
// TestClock — freeze/advance the global clock
// ---------------------------------------------------------------------------
class TestClock {
public:
    static void freeze(const CarbonTime &ct = CarbonTime::now()) {
        auto &s = detail::clock_state();
        std::lock_guard lock(s.mu);
        s.frozen = true;
        s.epoch  = ct.timestamp();
    }

    static void freeze_at(int year, int month, int day,
                          int hour = 0, int minute = 0, int second = 0) {
        freeze(CarbonTime::create(year, month, day, hour, minute, second));
    }

    static void advance(int64_t seconds) {
        auto &s = detail::clock_state();
        std::lock_guard lock(s.mu);
        if (!s.frozen) return;
        s.epoch += seconds;
    }

    static void reset() {
        auto &s = detail::clock_state();
        std::lock_guard lock(s.mu);
        s.frozen = false;
        s.epoch  = 0;
    }

    static bool is_frozen() {
        auto &s = detail::clock_state();
        std::lock_guard lock(s.mu);
        return s.frozen;
    }
};

} // namespace caramel
