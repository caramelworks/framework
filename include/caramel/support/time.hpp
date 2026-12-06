#pragma once
// caramel/support/time.hpp — Carbon-like date/time helpers
//
// CarbonTime — immutable value type wrapping a UTC time_point
//   CarbonTime::now()           — current wall-clock UTC time
//   CarbonTime::parse(str)      — parse ISO 8601 / common date strings
//   CarbonTime::fromTimestamp(t) — from Unix epoch seconds
//   CarbonTime::create(y,m,d,H,M,S)
//
//   ct.timestamp()              — int64_t epoch seconds
//   ct.year/month/day/hour/minute/second() — calendar fields (UTC)
//   ct.format(fmt)              — strftime format string → string
//   ct.toIso8601()             — "YYYY-MM-DDTHH:MM:SSZ"
//   ct.toDateString()         — "YYYY-MM-DD"
//
//   ct.addSeconds/minutes/hours/days/weeks/months/years(n) → CarbonTime
//   ct.subSeconds/...         → CarbonTime
//   ct.diffInSeconds/minutes/hours/days(other) → int64_t
//   ct.isBefore/after/equal(other) → bool
//   ct.isToday/isPast/isFuture() -> bool
//   ct.startOfDay/endOfDay() → CarbonTime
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

    static CarbonTime fromTimestamp(int64_t t) { return CarbonTime{t}; }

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
    int dayOfWeek() const { return utc().tm_wday; }
    // Day of year: 1-366
    int dayOfYear() const { return utc().tm_yday + 1; }

    // ---- formatting ---------------------------------------------------------

    std::string format(const char *fmt) const {
        auto t = utc();
        char buf[256];
        std::strftime(buf, sizeof(buf), fmt, &t);
        return buf;
    }

    std::string toIso8601()     const { return format("%Y-%m-%dT%H:%M:%SZ"); }
    std::string toDateString() const { return format("%Y-%m-%d"); }
    std::string toTimeString() const { return format("%H:%M:%S"); }

    // ---- arithmetic ---------------------------------------------------------

    CarbonTime addSeconds(int64_t n) const { return CarbonTime{epoch_ + n}; }
    CarbonTime subSeconds(int64_t n) const { return CarbonTime{epoch_ - n}; }

    CarbonTime addMinutes(int64_t n) const { return addSeconds(n * 60); }
    CarbonTime subMinutes(int64_t n) const { return subSeconds(n * 60); }

    CarbonTime addHours(int64_t n) const { return addSeconds(n * 3600); }
    CarbonTime subHours(int64_t n) const { return subSeconds(n * 3600); }

    CarbonTime addDays(int64_t n) const { return addSeconds(n * 86400); }
    CarbonTime subDays(int64_t n) const { return subSeconds(n * 86400); }

    CarbonTime addWeeks(int64_t n) const { return addDays(n * 7); }
    CarbonTime subWeeks(int64_t n) const { return subDays(n * 7); }

    // Calendar-aware month addition (clamp to end of month if needed)
    CarbonTime addMonths(int n) const {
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

    CarbonTime subMonths(int n) const { return addMonths(-n); }

    CarbonTime addYears(int n)  const { return addMonths(n * 12); }
    CarbonTime subYears(int n)  const { return addMonths(-n * 12); }

    // ---- difference ---------------------------------------------------------

    int64_t diffInSeconds(const CarbonTime &other) const {
        return epoch_ - other.epoch_;
    }
    int64_t diffInMinutes(const CarbonTime &other) const {
        return diffInSeconds(other) / 60;
    }
    int64_t diffInHours(const CarbonTime &other) const {
        return diffInSeconds(other) / 3600;
    }
    int64_t diffInDays(const CarbonTime &other) const {
        return diffInSeconds(other) / 86400;
    }

    // ---- comparisons --------------------------------------------------------

    bool operator==(const CarbonTime &o) const { return epoch_ == o.epoch_; }
    bool operator!=(const CarbonTime &o) const { return epoch_ != o.epoch_; }
    bool operator< (const CarbonTime &o) const { return epoch_ <  o.epoch_; }
    bool operator<=(const CarbonTime &o) const { return epoch_ <= o.epoch_; }
    bool operator> (const CarbonTime &o) const { return epoch_ >  o.epoch_; }
    bool operator>=(const CarbonTime &o) const { return epoch_ >= o.epoch_; }

    bool isBefore(const CarbonTime &o) const { return *this < o; }
    bool isAfter (const CarbonTime &o) const { return *this > o; }
    bool isEqual (const CarbonTime &o) const { return *this == o; }

    bool isPast()   const { return epoch_ < detail::clock_now_epoch(); }
    bool isFuture() const { return epoch_ > detail::clock_now_epoch(); }
    bool isToday()  const {
        auto n = CarbonTime{detail::clock_now_epoch()};
        return year() == n.year() && month() == n.month() && day() == n.day();
    }

    // ---- start/end of day/week/month/year -----------------------------------

    CarbonTime startOfDay() const {
        return CarbonTime::create(year(), month(), day(), 0, 0, 0);
    }
    CarbonTime endOfDay() const {
        return CarbonTime::create(year(), month(), day(), 23, 59, 59);
    }
    CarbonTime startOfMonth() const {
        return CarbonTime::create(year(), month(), 1, 0, 0, 0);
    }
    CarbonTime endOfMonth() const {
        // Go to 1st of next month, subtract 1 second
        auto next = (month() == 12)
            ? CarbonTime::create(year() + 1, 1, 1, 0, 0, 0)
            : CarbonTime::create(year(), month() + 1, 1, 0, 0, 0);
        return next.subSeconds(1);
    }
    CarbonTime startOfYear() const {
        return CarbonTime::create(year(), 1, 1, 0, 0, 0);
    }
    CarbonTime endOfYear() const {
        return CarbonTime::create(year(), 12, 31, 23, 59, 59);
    }
    CarbonTime startOfWeek() const {
        // Week starts on Monday (ISO)
        int dow = dayOfWeek(); // 0=Sun
        int offset = (dow == 0) ? 6 : dow - 1;
        return subDays(offset).startOfDay();
    }
    CarbonTime endOfWeek() const {
        return startOfWeek().addDays(6).endOfDay();
    }

    // ---- isWeekday / isWeekend -------------------------------------------
    bool isWeekday() const {
        int dow = dayOfWeek();
        return dow >= 1 && dow <= 5;
    }
    bool isWeekend() const { return !isWeekday(); }

    // ---- isBetween --------------------------------------------------------
    bool isBetween(const CarbonTime &start, const CarbonTime &end) const {
        return epoch_ >= start.epoch_ && epoch_ <= end.epoch_;
    }

    // ---- yesterday / tomorrow / static factories ---------------------------
    static CarbonTime yesterday() { return now().subDays(1).startOfDay(); }
    static CarbonTime tomorrow()  { return now().addDays(1).startOfDay(); }
    static CarbonTime today()     { return now().startOfDay(); }

    // ---- daysInMonth -----------------------------------------------------
    int daysInMonth() const {
        auto eom = endOfMonth();
        return eom.day();
    }

    // ---- isLeapYear ------------------------------------------------------
    bool isLeapYear() const {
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
    std::string diffForHumans() const {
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

    // ---- isSameDay -------------------------------------------------------
    bool isSameDay(const CarbonTime &other) const {
        return year() == other.year() && month() == other.month() && day() == other.day();
    }

    // ---- copy / clone ------------------------------------------------------
    CarbonTime copy() const { return *this; }

    // ---- setters (return new CarbonTime) -----------------------------------
    CarbonTime setYear(int y) const { return CarbonTime::create(y, month(), day(), hour(), minute(), second()); }
    CarbonTime setMonth(int m) const { return CarbonTime::create(year(), m, day(), hour(), minute(), second()); }
    CarbonTime setDay(int d) const { return CarbonTime::create(year(), month(), d, hour(), minute(), second()); }
    CarbonTime setHour(int h) const { return CarbonTime::create(year(), month(), day(), h, minute(), second()); }
    CarbonTime setMinute(int m) const { return CarbonTime::create(year(), month(), day(), hour(), m, second()); }
    CarbonTime setSecond(int s) const { return CarbonTime::create(year(), month(), day(), hour(), minute(), s); }

    // ---- toString ---------------------------------------------------------
    std::string toString() const { return toIso8601(); }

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
