// tests/broadcasting.cpp — unit tests for Caramel broadcasting
#include <caramel/broadcasting/broadcast.hpp>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Concrete broadcastable events
// ---------------------------------------------------------------------------

struct OrderShipped {
    int order_id;

    std::vector<BroadcastChannel> broadcast_on() const {
        return { PrivateChannel("orders." + std::to_string(order_id)) };
    }
    std::string broadcast_as() const { return "OrderShipped"; }
    std::unordered_map<std::string,std::string> broadcast_with() const {
        return { {"order_id", std::to_string(order_id)}, {"status", "shipped"} };
    }
};

struct ChatMessage {
    std::string room;
    std::string text;

    std::vector<BroadcastChannel> broadcast_on() const {
        return { Channel("chat." + room), PresenceChannel("room." + room) };
    }
    std::string broadcast_as() const { return "ChatMessage"; }
    std::unordered_map<std::string,std::string> broadcast_with() const {
        return { {"room", room}, {"text", text} };
    }
};

struct BroadcastToAll {
    std::vector<BroadcastChannel> broadcast_on() const {
        return { Channel("public") };
    }
    std::string broadcast_as() const { return "Announcement"; }
    std::unordered_map<std::string,std::string> broadcast_with() const { return {}; }
};

// ---------------------------------------------------------------------------

static void test_channel_types() {
    std::cout << "--- Channel types ---\n";
    auto pub = Channel("news");
    require(pub.name    == "news",         "public channel name");
    require(pub.is_public(),               "public channel type");
    require(!pub.is_private(),             "not private");
    require(!pub.is_presence(),            "not presence");

    auto priv = PrivateChannel("orders.42");
    require(priv.name   == "orders.42",    "private channel name");
    require(priv.is_private(),             "private channel type");

    auto pres = PresenceChannel("room.1");
    require(pres.name   == "room.1",       "presence channel name");
    require(pres.is_presence(),            "presence channel type");
}

static void test_broadcast_event_concept() {
    std::cout << "--- BroadcastableEvent concept ---\n";
    static_assert(BroadcastableEvent<OrderShipped>,   "OrderShipped satisfies concept");
    static_assert(BroadcastableEvent<ChatMessage>,    "ChatMessage satisfies concept");
    static_assert(BroadcastableEvent<BroadcastToAll>, "BroadcastToAll satisfies concept");
    require(true, "BroadcastableEvent concept verified");
}

static void test_fake_broadcast_event() {
    std::cout << "--- FakeBroadcast::event ---\n";
    FakeBroadcast fake;
    fake.assert_nothing_broadcast();

    OrderShipped ev{42};
    fake.event(ev);

    require(fake.broadcast_count() == 1,              "1 event recorded");
    require(fake.was_broadcast_on("orders.42"),       "broadcast on correct channel");
    require(!fake.was_broadcast_on("orders.99"),      "not on other channel");
    require(fake.events()[0].event_name == "OrderShipped", "event name correct");
    require(fake.events()[0].payload.at("status") == "shipped", "payload correct");
}

static void test_fake_multiple_channels() {
    std::cout << "--- FakeBroadcast multi-channel event ---\n";
    FakeBroadcast fake;
    ChatMessage ev{"general", "Hello!"};
    fake.event(ev);

    require(fake.broadcast_count() == 1,          "1 event (multi-channel)");
    require(fake.was_broadcast_on("chat.general"), "public channel");
    require(fake.was_broadcast_on("room.general"), "presence channel");

    fake.assert_on("chat.general");
    fake.assert_event("ChatMessage");
}

static void test_fake_raw() {
    std::cout << "--- FakeBroadcast::raw ---\n";
    FakeBroadcast fake;
    fake.raw("orders.1", "PaymentReceived", {{"amount", "99.99"}});

    require(fake.broadcast_count() == 1,              "1 raw event");
    require(fake.was_broadcast_on("orders.1"),        "correct channel");
    require(fake.events()[0].event_name == "PaymentReceived", "event name");
    require(fake.events()[0].payload.at("amount") == "99.99", "payload");
}

static void test_fake_assert_nothing() {
    std::cout << "--- FakeBroadcast assert_nothing_broadcast ---\n";
    FakeBroadcast fake;
    OrderShipped ev{1};
    fake.event(ev);

    bool threw = false;
    try { fake.assert_nothing_broadcast(); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "throws when events recorded");
}

static void test_fake_assert_on_throws() {
    std::cout << "--- FakeBroadcast assert_on throws ---\n";
    FakeBroadcast fake;
    bool threw = false;
    try { fake.assert_on("missing.channel"); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "throws for missing channel");
}

static void test_fake_reset() {
    std::cout << "--- FakeBroadcast reset ---\n";
    FakeBroadcast fake;
    OrderShipped ev{5};
    fake.event(ev);
    require(fake.broadcast_count() == 1, "1 before reset");
    fake.reset();
    require(fake.broadcast_count() == 0, "0 after reset");
    fake.assert_nothing_broadcast();
}

static void test_channel_authorization() {
    std::cout << "--- Channel authorization ---\n";
    BroadcastManager mgr;

    // Exact match
    mgr.channel("orders.42", [](const std::string &, const std::string &user) {
        return user == "alice";
    });

    // Pattern match
    mgr.channel("orders.{id}", [](const std::string &ch, const std::string &user) {
        (void)ch;
        return user == "bob" || user == "admin";
    });

    require(mgr.authorize("orders.42", "alice"),  "exact: alice authorized");
    require(!mgr.authorize("orders.42", "bob"),   "exact: bob denied (exact wins)");
    require(mgr.authorize("orders.99", "bob"),    "pattern: bob authorized");
    require(mgr.authorize("orders.99", "admin"),  "pattern: admin authorized");
    require(!mgr.authorize("orders.99", "alice"), "pattern: alice denied");
    require(!mgr.authorize("unknown", "alice"),   "unknown channel denied");
}

static void test_broadcast_manager_event() {
    std::cout << "--- BroadcastManager::event ---\n";
    std::vector<std::string> log;
    BroadcastManager mgr(std::make_unique<LogBroadcastDriver>(
        [&log](const std::string &s) { log.push_back(s); }
    ));

    OrderShipped ev{10};
    mgr.event(ev);

    require(log.size() == 1,                            "1 log entry");
    require(log[0].find("OrderShipped") != std::string::npos, "event name in log");
    require(log[0].find("orders.10")    != std::string::npos, "channel in log");
}

static void test_broadcast_manager_raw() {
    std::cout << "--- BroadcastManager::raw ---\n";
    std::vector<std::string> log;
    BroadcastManager mgr(std::make_unique<LogBroadcastDriver>(
        [&log](const std::string &s) { log.push_back(s); }
    ));

    mgr.raw("notify.1", "PushAlert", {{"msg", "hello"}});
    require(log.size() == 1,                        "1 log entry");
    require(log[0].find("PushAlert") != std::string::npos, "event name in log");
}

static void test_null_driver() {
    std::cout << "--- NullBroadcastDriver ---\n";
    BroadcastManager mgr(std::make_unique<NullBroadcastDriver>());
    OrderShipped ev{1};
    mgr.event(ev); // should not throw or crash
    require(true, "null driver: no crash");
}

static void test_fake_driver() {
    std::cout << "--- FakeBroadcastDriver ---\n";
    auto driver = std::make_unique<FakeBroadcastDriver>();
    FakeBroadcastDriver *drv_ptr = driver.get();
    BroadcastManager mgr(std::move(driver));

    OrderShipped ev{7};
    mgr.event(ev);

    require(drv_ptr->fake.broadcast_count() == 1,       "driver fake recorded 1");
    require(drv_ptr->fake.was_broadcast_on("orders.7"), "driver fake: correct channel");
}

static void test_broadcast_to_all() {
    std::cout << "--- BroadcastToAll: public channel ---\n";
    FakeBroadcast fake;
    BroadcastToAll ev;
    fake.event(ev);
    require(fake.was_broadcast_on("public"),        "public channel recorded");
    require(fake.events()[0].payload.empty(),       "no payload");
    require(fake.events()[0].event_name == "Announcement", "event name");
}

int main() {
    test_channel_types();
    test_broadcast_event_concept();

    test_fake_broadcast_event();
    test_fake_multiple_channels();
    test_fake_raw();
    test_fake_assert_nothing();
    test_fake_assert_on_throws();
    test_fake_reset();

    test_channel_authorization();

    test_broadcast_manager_event();
    test_broadcast_manager_raw();
    test_null_driver();
    test_fake_driver();
    test_broadcast_to_all();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
