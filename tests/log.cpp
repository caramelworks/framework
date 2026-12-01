#include <caramel/log/logger.hpp>
#include <iostream>
#include <string>
#include <filesystem>
#include <fstream>

using namespace caramel::log;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void test_level_ordering() {
    std::cout << "--- level ordering ---\n";
    require(static_cast<int>(Level::Debug)     == 0, "Debug=0");
    require(static_cast<int>(Level::Emergency) == 7, "Emergency=7");
    require(Level::Debug < Level::Info,     "Debug < Info");
    require(Level::Warning < Level::Error,  "Warning < Error");
    require(Level::Critical < Level::Alert, "Critical < Alert");
}

static void test_level_names() {
    std::cout << "--- level_name() ---\n";
    require(std::string(level_name(Level::Debug))     == "DEBUG",     "DEBUG");
    require(std::string(level_name(Level::Info))      == "INFO",      "INFO");
    require(std::string(level_name(Level::Warning))   == "WARNING",   "WARNING");
    require(std::string(level_name(Level::Emergency)) == "EMERGENCY", "EMERGENCY");
}

static void test_null_sink() {
    std::cout << "--- NullSink (no crash) ---\n";
    auto ch = std::make_shared<Channel>("test");
    ch->add_sink(std::make_shared<NullSink>());
    Logger log{{ch}};
    log.info("hello");
    log.debug("debug");
    log.emergency("boom");
    require(true, "NullSink no crash");
}

static void test_memory_sink_basic() {
    std::cout << "--- MemorySink basic capture ---\n";
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("mem");
    ch->add_sink(sink);
    Logger log{{ch}};

    log.info("hello info");
    log.debug("debug msg");
    log.error("oops");

    auto recs = sink->records();
    require(recs.size() == 3,                          "3 records captured");
    require(recs[0].level   == Level::Info,            "first is INFO");
    require(recs[0].message == "hello info",           "first message");
    require(recs[1].level   == Level::Debug,           "second is DEBUG");
    require(recs[2].level   == Level::Error,           "third is ERROR");
    require(sink->has_level(Level::Error),             "has_level(Error)");
    require(sink->has_message("oops"),                 "has_message(oops)");
    require(!sink->has_message("missing"),             "missing message absent");
}

static void test_min_level_filter() {
    std::cout << "--- Channel min_level filter ---\n";
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("filtered");
    ch->add_sink(sink).min_level(Level::Warning);
    Logger log{{ch}};

    log.debug("skip me");
    log.info("skip me too");
    log.warning("pass");
    log.error("pass too");

    auto recs = sink->records();
    require(recs.size() == 2,                "only 2 records pass filter");
    require(recs[0].level == Level::Warning, "first is WARNING");
    require(recs[1].level == Level::Error,   "second is ERROR");
}

static void test_context() {
    std::cout << "--- Logger context ---\n";
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("ctx");
    ch->add_sink(sink);
    Logger log{{ch}};
    log.context({{"user_id", "42"}, {"ip", "127.0.0.1"}});
    log.info("login");

    auto recs = sink->records();
    require(recs.size() == 1, "one record");
    require(recs[0].context.count("user_id") > 0,      "user_id in context");
    require(recs[0].context.at("user_id") == "42",     "user_id=42");
    require(recs[0].context.count("ip") > 0,           "ip in context");
}

static void test_with_context() {
    std::cout << "--- Logger::with_context (non-mutating) ---\n";
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("wc");
    ch->add_sink(sink);

    Logger orig{{ch}};
    orig.context({{"req", "1"}});
    Logger copy = orig.with_context({{"span", "abc"}});

    orig.info("original");
    copy.info("copy");

    auto recs = sink->records();
    require(recs.size() == 2, "2 records");
    require(recs[0].context.count("req") > 0,   "orig has req");
    require(recs[0].context.count("span") == 0, "orig lacks span");
    require(recs[1].context.count("req") > 0,   "copy has req");
    require(recs[1].context.count("span") > 0,  "copy has span");
}

static void test_stack_channels() {
    std::cout << "--- stack channels ---\n";
    auto sink1 = std::make_shared<MemorySink>();
    auto sink2 = std::make_shared<MemorySink>();

    LogManager mgr;
    mgr.channel("ch1").add_sink(sink1);
    mgr.channel("ch2").add_sink(sink2);

    auto log = mgr.stack({"ch1", "ch2"});
    log.info("broadcast");

    require(sink1->records().size() == 1, "ch1 got record");
    require(sink2->records().size() == 1, "ch2 got record");
    require(sink1->records()[0].message == "broadcast", "ch1 message correct");
    require(sink2->records()[0].message == "broadcast", "ch2 message correct");
}

static void test_channel_name_in_record() {
    std::cout << "--- channel name in record ---\n";
    auto sink = std::make_shared<MemorySink>();

    LogManager mgr;
    mgr.channel("payments").add_sink(sink);
    mgr.driver("payments").error("charge failed");

    auto recs = sink->records();
    require(recs.size() == 1,                     "one record");
    require(recs[0].channel == "payments",        "channel name in record");
}

static void test_default_channel() {
    std::cout << "--- LogManager default channel ---\n";
    auto sink = std::make_shared<MemorySink>();
    LogManager mgr;
    mgr.channel("app").add_sink(sink);
    mgr.set_default("app");
    require(mgr.default_channel() == "app", "default channel set");

    mgr.logger().info("via default");
    require(sink->records().size() == 1, "default channel used");
}

static void test_multiple_sinks() {
    std::cout << "--- multiple sinks on one channel ---\n";
    auto s1 = std::make_shared<MemorySink>();
    auto s2 = std::make_shared<MemorySink>();
    auto ch = std::make_shared<Channel>("multi");
    ch->add_sink(s1).add_sink(s2);
    Logger log{{ch}};
    log.warning("fan-out");

    require(s1->records().size() == 1, "sink1 got record");
    require(s2->records().size() == 1, "sink2 got record");
}

static void test_clear_sink() {
    std::cout << "--- MemorySink::clear ---\n";
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("x");
    ch->add_sink(sink);
    Logger log{{ch}};
    log.info("a");
    log.info("b");
    require(sink->records().size() == 2, "2 before clear");
    sink->clear();
    require(sink->records().empty(), "empty after clear");
}

static void test_all_log_levels() {
    std::cout << "--- all 8 log levels ---\n";
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("levels");
    ch->add_sink(sink);
    Logger log{{ch}};

    log.debug("d"); log.info("i"); log.notice("n"); log.warning("w");
    log.error("e"); log.critical("c"); log.alert("a"); log.emergency("x");

    auto recs = sink->records();
    require(recs.size() == 8, "8 records");
    require(recs[0].level == Level::Debug,     "debug first");
    require(recs[7].level == Level::Emergency, "emergency last");
}

static void test_file_sink() {
    std::cout << "--- FileSink ---\n";
    auto tmp = std::filesystem::temp_directory_path() / "caramel_log_test.log";
    std::filesystem::remove(tmp);

    {
        auto ch = std::make_shared<Channel>("file");
        ch->add_sink(std::make_shared<FileSink>(tmp));
        Logger log{{ch}};
        log.info("line one");
        log.error("line two");
        log.flush();
    }

    require(std::filesystem::exists(tmp), "log file created");
    std::ifstream f(tmp);
    std::string line1, line2;
    std::getline(f, line1);
    std::getline(f, line2);
    require(line1.find("INFO") != std::string::npos,  "INFO in first line");
    require(line1.find("line one") != std::string::npos, "message in first line");
    require(line2.find("ERROR") != std::string::npos, "ERROR in second line");

    std::filesystem::remove(tmp);
}

static void test_format_includes_context() {
    std::cout << "--- format includes context ---\n";
    LogRecord r;
    r.level     = Level::Info;
    r.message   = "test";
    r.channel   = "app";
    r.timestamp = std::chrono::system_clock::now();
    r.context   = {{"k", "v"}};
    std::string s = detail::format_record(r);
    require(s.find("k=v") != std::string::npos,  "context in formatted output");
    require(s.find("INFO") != std::string::npos, "level in formatted output");
    require(s.find("test") != std::string::npos, "message in formatted output");
}

static void test_timestamp_in_record() {
    std::cout << "--- timestamp set in record ---\n";
    auto before = std::chrono::system_clock::now();
    auto sink = std::make_shared<MemorySink>();
    auto ch   = std::make_shared<Channel>("ts");
    ch->add_sink(sink);
    Logger log{{ch}};
    log.info("now");
    auto after = std::chrono::system_clock::now();

    auto t = sink->records()[0].timestamp;
    require(t >= before && t <= after, "timestamp within [before, after]");
}

int main() {
    test_level_ordering();
    test_level_names();
    test_null_sink();
    test_memory_sink_basic();
    test_min_level_filter();
    test_context();
    test_with_context();
    test_stack_channels();
    test_channel_name_in_record();
    test_default_channel();
    test_multiple_sinks();
    test_clear_sink();
    test_all_log_levels();
    test_file_sink();
    test_format_includes_context();
    test_timestamp_in_record();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
