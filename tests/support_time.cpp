#include <caramel/support/time.hpp>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// RAII guard that always resets the test clock
struct ClockGuard {
    ~ClockGuard() { TestClock::reset(); }
};

static void test_create() {
    std::cout << "--- CarbonTime::create ---\n";
    auto ct = CarbonTime::create(2024, 3, 15, 10, 30, 45);
    require(ct.year()   == 2024, "year");
    require(ct.month()  == 3,    "month");
    require(ct.day()    == 15,   "day");
    require(ct.hour()   == 10,   "hour");
    require(ct.minute() == 30,   "minute");
    require(ct.second() == 45,   "second");
}

static void test_fromTimestamp() {
    std::cout << "--- fromTimestamp / timestamp roundtrip ---\n";
    int64_t ts = 1710496800; // 2024-03-15 10:00:00 UTC
    auto ct = CarbonTime::fromTimestamp(ts);
    require(ct.timestamp() == ts, "timestamp roundtrip");
    require(ct.year() == 2024, "year from timestamp");
}

static void test_parse() {
    std::cout << "--- CarbonTime::parse ---\n";
    auto d = CarbonTime::parse("2024-06-01");
    require(d.year()  == 2024, "parse date year");
    require(d.month() == 6,    "parse date month");
    require(d.day()   == 1,    "parse date day");

    auto dt = CarbonTime::parse("2024-06-01T12:30:00");
    require(dt.hour()   == 12, "parse datetime hour");
    require(dt.minute() == 30, "parse datetime minute");

    auto dt2 = CarbonTime::parse("2024-06-01 09:00:00");
    require(dt2.hour() == 9, "parse space-separated datetime");

    bool threw = false;
    try { CarbonTime::parse("not-a-date"); } catch (...) { threw = true; }
    require(threw, "invalid parse throws");
}

static void test_format() {
    std::cout << "--- format / toIso8601 / toDateString ---\n";
    auto ct = CarbonTime::create(2024, 1, 5, 8, 9, 7);
    require(ct.toDateString() == "2024-01-05", "toDateString");
    require(ct.toIso8601()     == "2024-01-05T08:09:07Z", "toIso8601");
    require(ct.toTimeString() == "08:09:07", "toTimeString");
}

static void test_addSeconds() {
    std::cout << "--- add/sub seconds ---\n";
    auto base = CarbonTime::create(2024, 1, 1, 0, 0, 0);
    auto plus = base.addSeconds(90);
    require(plus.minute() == 1 && plus.second() == 30, "add 90s → 1m30s");
    auto minus = plus.subSeconds(30);
    require(minus.second() == 0 && minus.minute() == 1, "sub 30s");
}

static void test_addMinutes_hours() {
    std::cout << "--- add/sub minutes/hours ---\n";
    auto base = CarbonTime::create(2024, 1, 1, 10, 0, 0);
    require(base.addMinutes(90).hour() == 11, "add 90 min → next hour");
    require(base.addHours(5).hour() == 15, "add 5 hours");
    require(base.subHours(3).hour() == 7, "sub 3 hours");
}

static void test_addDays_weeks() {
    std::cout << "--- add/sub days/weeks ---\n";
    auto base = CarbonTime::create(2024, 3, 1);
    require(base.addDays(30).day() == 31 && base.addDays(30).month() == 3, "add 30 days March→March 31");
    require(base.addWeeks(1).day() == 8, "add 1 week");
    require(base.subDays(1).month() == 2, "sub 1 day → Feb");
}

static void test_addMonths() {
    std::cout << "--- add/sub months ---\n";
    auto base = CarbonTime::create(2024, 1, 31);
    auto feb  = base.addMonths(1);
    // Jan 31 + 1 month → Feb 31 normalises to Mar 2 (2024 is leap year → Feb has 29 days)
    require(feb.month() == 3, "Jan31 + 1 month overflows to March");

    auto jan31  = CarbonTime::create(2024, 3, 31).subMonths(2);
    // March 31 - 2 months → Jan 31
    require(jan31.month() == 1 && jan31.day() == 31, "March31 - 2 months → Jan 31");
}

static void test_addYears() {
    std::cout << "--- add/sub years ---\n";
    auto base = CarbonTime::create(2020, 2, 29); // leap day
    auto y4   = base.addYears(4); // 2024 is also leap
    require(y4.year() == 2024 && y4.month() == 2 && y4.day() == 29, "leap day +4 years");
    auto y1   = base.addYears(1); // 2021 is not leap → Feb 29 → Mar 1
    require(y1.year() == 2021 && y1.month() == 3 && y1.day() == 1, "leap day +1 year normalises");
}

static void test_diff() {
    std::cout << "--- diff_in_* ---\n";
    auto a = CarbonTime::create(2024, 1, 1, 0, 0, 0);
    auto b = CarbonTime::create(2024, 1, 2, 1, 0, 0);
    require(b.diffInSeconds(a) == 90000, "diff 25h in seconds");
    require(b.diffInHours(a)   == 25,    "diff 25h in hours");
    require(b.diffInDays(a)    == 1,     "diff 25h in days (truncated)");
    require(a.diffInSeconds(b) == -90000, "negative diff");
}

static void test_comparisons() {
    std::cout << "--- comparisons ---\n";
    auto a = CarbonTime::create(2024, 1, 1);
    auto b = CarbonTime::create(2024, 1, 2);
    require(a < b,  "a < b");
    require(b > a,  "b > a");
    require(a <= a, "a <= a");
    require(a == CarbonTime::create(2024, 1, 1), "equality");
    require(a != b, "inequality");
    require(a.isBefore(b), "isBefore");
    require(b.isAfter(a),  "isAfter");
    require(a.isEqual(CarbonTime::create(2024, 1, 1)), "isEqual");
}

static void test_start_endOfDay() {
    std::cout << "--- startOfDay / endOfDay ---\n";
    auto ct = CarbonTime::create(2024, 6, 15, 14, 30, 59);
    auto s  = ct.startOfDay();
    auto e  = ct.endOfDay();
    require(s.hour() == 0 && s.minute() == 0 && s.second() == 0, "startOfDay midnight");
    require(e.hour() == 23 && e.minute() == 59 && e.second() == 59, "endOfDay 23:59:59");
    require(s.day() == 15 && e.day() == 15, "same day");
}

static void test_dayOfWeek_year() {
    std::cout << "--- dayOfWeek / dayOfYear ---\n";
    // 2024-01-01 is Monday (dayOfWeek = 1)
    auto ct = CarbonTime::create(2024, 1, 1);
    require(ct.dayOfWeek() == 1, "2024-01-01 is Monday");
    require(ct.dayOfYear() == 1, "2024-01-01 is day 1 of year");

    auto dec31 = CarbonTime::create(2024, 12, 31);
    require(dec31.dayOfYear() == 366, "2024-12-31 is day 366 (leap year)");
}

static void test_clock_freeze() {
    std::cout << "--- TestClock::freeze ---\n";
    ClockGuard g;
    auto fixed = CarbonTime::create(2024, 6, 1, 12, 0, 0);
    TestClock::freeze(fixed);
    require(TestClock::is_frozen(), "clock is frozen");

    auto now1 = CarbonTime::now();
    auto now2 = CarbonTime::now();
    require(now1 == now2, "frozen: now() returns same value");
    require(now1.year() == 2024 && now1.month() == 6, "frozen at correct date");
}

static void test_clock_freeze_at() {
    std::cout << "--- TestClock::freeze_at ---\n";
    ClockGuard g;
    TestClock::freeze_at(2025, 12, 25, 9, 0, 0);
    auto ct = CarbonTime::now();
    require(ct.year() == 2025 && ct.month() == 12 && ct.day() == 25, "freeze_at date");
    require(ct.hour() == 9, "freeze_at hour");
}

static void test_clock_advance() {
    std::cout << "--- TestClock::advance ---\n";
    ClockGuard g;
    TestClock::freeze_at(2024, 1, 1, 0, 0, 0);
    TestClock::advance(3600); // +1 hour
    require(CarbonTime::now().hour() == 1, "advance 1 hour");
    TestClock::advance(86400); // +1 day
    require(CarbonTime::now().day() == 2, "advance 1 day");
}

static void test_clock_reset() {
    std::cout << "--- TestClock::reset ---\n";
    ClockGuard g;
    TestClock::freeze_at(2000, 1, 1);
    TestClock::reset();
    require(!TestClock::is_frozen(), "not frozen after reset");
    // now() should return current wall time (not 2000)
    require(CarbonTime::now().year() >= 2024, "reset returns real year");
}

static void test_isPast_future() {
    std::cout << "--- isPast / isFuture ---\n";
    ClockGuard g;
    TestClock::freeze_at(2024, 6, 15);
    auto past   = CarbonTime::create(2024, 1, 1);
    auto future = CarbonTime::create(2025, 1, 1);
    auto now_ct = CarbonTime::now();
    require(past.isPast(),     "2024-01-01 is past relative to June");
    require(future.isFuture(), "2025-01-01 is future");
    require(!now_ct.isPast(),  "now is not past");
}

static void test_isToday() {
    std::cout << "--- isToday ---\n";
    ClockGuard g;
    TestClock::freeze_at(2024, 6, 15, 10, 0, 0);
    auto today  = CarbonTime::create(2024, 6, 15, 23, 59, 59);
    auto yest   = CarbonTime::create(2024, 6, 14);
    auto tom    = CarbonTime::create(2024, 6, 16);
    require(today.isToday(), "same-day isToday");
    require(!yest.isToday(), "yesterday is not today");
    require(!tom.isToday(),  "tomorrow is not today");
}

int main() {
    test_create();
    test_fromTimestamp();
    test_parse();
    test_format();
    test_addSeconds();
    test_addMinutes_hours();
    test_addDays_weeks();
    test_addMonths();
    test_addYears();
    test_diff();
    test_comparisons();
    test_start_endOfDay();
    test_dayOfWeek_year();
    test_clock_freeze();
    test_clock_freeze_at();
    test_clock_advance();
    test_clock_reset();
    test_isPast_future();
    test_isToday();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
