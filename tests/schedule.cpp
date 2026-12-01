// tests/schedule.cpp — unit tests for caramel task scheduler
#include <caramel/console/schedule.hpp>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel::console;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// Make a tm struct (fields: min, hour, mday, mon[1-12], wday[0=Sun])
static std::tm make_tm(int min, int hour, int mday = 1, int mon = 1, int wday = 1) {
    std::tm t{};
    t.tm_min  = min;
    t.tm_hour = hour;
    t.tm_mday = mday;
    t.tm_mon  = mon - 1;  // tm_mon is 0-based
    t.tm_wday = wday;
    return t;
}

// ---------------------------------------------------------------------------

static void test_cron_every_minute() {
    std::cout << "--- CronExpression every_minute ---\n";
    auto ce = CronExpression::parse("* * * * *");
    for (int m = 0; m < 60; ++m)
        for (int h = 0; h < 24; ++h)
            require(ce.matches(make_tm(m, h)), "every_minute matches all times");
    // Only test one combination explicitly
    require(ce.matches(make_tm(0, 0)),  "* matches 00:00");
    require(ce.matches(make_tm(59, 23)),"* matches 23:59");
}

static void test_cron_specific() {
    std::cout << "--- CronExpression specific time ---\n";
    auto ce = CronExpression::parse("30 9 * * *");  // 09:30 every day
    require(ce.matches(make_tm(30, 9)),  "matches 09:30");
    require(!ce.matches(make_tm(31, 9)), "rejects 09:31");
    require(!ce.matches(make_tm(30, 8)), "rejects 08:30");
}

static void test_cron_step() {
    std::cout << "--- CronExpression step (*/5) ---\n";
    auto ce = CronExpression::parse("*/5 * * * *");
    require(ce.matches(make_tm(0, 0)),   "*/5 matches minute 0");
    require(ce.matches(make_tm(5, 0)),   "*/5 matches minute 5");
    require(ce.matches(make_tm(55, 0)),  "*/5 matches minute 55");
    require(!ce.matches(make_tm(1, 0)),  "*/5 rejects minute 1");
    require(!ce.matches(make_tm(7, 0)),  "*/5 rejects minute 7");
}

static void test_cron_range() {
    std::cout << "--- CronExpression range (1-5) ---\n";
    auto ce = CronExpression::parse("0 0 * * 1-5");  // weekdays
    require(ce.matches(make_tm(0, 0, 1, 1, 1)),  "Monday matches");
    require(ce.matches(make_tm(0, 0, 1, 1, 5)),  "Friday matches");
    require(!ce.matches(make_tm(0, 0, 1, 1, 0)), "Sunday rejected");
    require(!ce.matches(make_tm(0, 0, 1, 1, 6)), "Saturday rejected");
}

static void test_cron_comma() {
    std::cout << "--- CronExpression comma (0,30) ---\n";
    auto ce = CronExpression::parse("0,30 * * * *");
    require(ce.matches(make_tm(0, 5)),   "minute 0 matches");
    require(ce.matches(make_tm(30, 5)),  "minute 30 matches");
    require(!ce.matches(make_tm(1, 5)),  "minute 1 rejected");
    require(!ce.matches(make_tm(29, 5)), "minute 29 rejected");
}

static void test_event_every_minute() {
    std::cout << "--- Event every_minute ---\n";
    int calls = 0;
    Schedule s;
    s.call([&]{ ++calls; }).every_minute();
    auto t = make_tm(42, 10);
    int ran = s.run_at(t);
    require(ran == 1,    "one event ran");
    require(calls == 1,  "callback called once");
}

static void test_event_daily_at() {
    std::cout << "--- Event daily_at ---\n";
    int calls = 0;
    Schedule s;
    s.call([&]{ ++calls; }).daily_at("08:30");
    require(s.run_at(make_tm(30, 8)) == 1, "runs at 08:30");
    require(calls == 1,                    "callback fired");
    require(s.run_at(make_tm(31, 8)) == 0, "doesn't run at 08:31");
    require(s.run_at(make_tm(30, 9)) == 0, "doesn't run at 09:30");
}

static void test_event_hourly() {
    std::cout << "--- Event hourly ---\n";
    Schedule s;
    int calls = 0;
    s.call([&]{ ++calls; }).hourly();
    require(s.run_at(make_tm(0, 5))  == 1, "runs at top of hour");
    require(s.run_at(make_tm(1, 5))  == 0, "doesn't run at :01");
    require(s.run_at(make_tm(0, 12)) == 1, "runs at noon");
}

static void test_event_weekly_on() {
    std::cout << "--- Event weekly_on ---\n";
    Schedule s;
    int calls = 0;
    s.call([&]{ ++calls; }).weekly_on(1, "09:00");  // Monday 09:00
    require(s.run_at(make_tm(0, 9, 1, 1, 1)) == 1, "runs on Monday");
    require(s.run_at(make_tm(0, 9, 1, 1, 2)) == 0, "doesn't run on Tuesday");
}

static void test_event_twice_daily() {
    std::cout << "--- Event twice_daily ---\n";
    Schedule s;
    int calls = 0;
    s.call([&]{ ++calls; }).twice_daily(1, 13);
    require(s.run_at(make_tm(0, 1)) == 1,  "runs at 01:00");
    require(s.run_at(make_tm(0, 13)) == 1, "runs at 13:00");
    require(calls == 2,                    "callback fired twice total");
    require(s.run_at(make_tm(0, 2)) == 0,  "doesn't run at 02:00");
}

static void test_event_when_filter() {
    std::cout << "--- Event when() filter ---\n";
    Schedule s;
    bool gate = false;
    int calls = 0;
    s.call([&]{ ++calls; }).every_minute().when([&]{ return gate; });
    require(s.run_at(make_tm(0, 0)) == 0, "blocked when gate=false");
    gate = true;
    require(s.run_at(make_tm(0, 0)) == 1, "runs when gate=true");
}

static void test_event_description() {
    std::cout << "--- Event description/name ---\n";
    Schedule s;
    s.call([]{ }).every_minute().description("heartbeat").name("hb");
    require(s.events()[0].get_description() == "heartbeat", "description set");
    require(s.events()[0].get_name() == "hb", "name set");
}

static void test_multiple_events() {
    std::cout << "--- Multiple events ---\n";
    Schedule s;
    int a = 0, b = 0, c = 0;
    s.call([&]{ ++a; }).every_minute();
    s.call([&]{ ++b; }).hourly();
    s.call([&]{ ++c; }).daily();
    // 00:00
    s.run_at(make_tm(0, 0));
    require(a == 1, "every_minute ran");
    require(b == 1, "hourly ran");
    require(c == 1, "daily ran");
    // 01:00
    s.run_at(make_tm(0, 1));
    require(a == 2, "every_minute ran again");
    require(b == 2, "hourly ran again");
    require(c == 1, "daily didn't run again");
    // 00:01
    s.run_at(make_tm(1, 0));
    require(a == 3, "every_minute at :01");
    require(b == 2, "hourly didn't run at :01");
}

static void test_yearly() {
    std::cout << "--- Event yearly_on ---\n";
    Schedule s;
    int calls = 0;
    s.call([&]{ ++calls; }).yearly_on(3, 15, "08:00");  // March 15 at 08:00
    require(s.run_at(make_tm(0, 8, 15, 3, 1)) == 1, "runs on March 15");
    require(s.run_at(make_tm(0, 8, 15, 4, 1)) == 0, "wrong month rejected");
    require(s.run_at(make_tm(0, 8, 14, 3, 1)) == 0, "wrong day rejected");
}

static void test_schedule_count() {
    std::cout << "--- Schedule count ---\n";
    Schedule s;
    s.call([]{ }).every_minute();
    s.call([]{ }).hourly();
    require(s.count() == 2, "schedule has 2 events");
}

int main() {
    test_cron_every_minute();
    test_cron_specific();
    test_cron_step();
    test_cron_range();
    test_cron_comma();
    test_event_every_minute();
    test_event_daily_at();
    test_event_hourly();
    test_event_weekly_on();
    test_event_twice_daily();
    test_event_when_filter();
    test_event_description();
    test_multiple_events();
    test_yearly();
    test_schedule_count();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
