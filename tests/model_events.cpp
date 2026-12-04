// tests/model_events.cpp — automatic model lifecycle events + tap() helper
//
// Verifies:
//   1. Model::save() on a new record fires: saving → creating → created → saved
//   2. Model::save() on an existing record fires: saving → updating → updated → saved
//   3. Model::delete_() fires: deleting → deleted
//   4. ObserverBus::clear_all() resets hooks
//   5. saving/saved fire on both insert and update paths
//   6. tap() global helper returns value and calls side-effect
//   7. value() helper invokes callable and returns result

#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/database/scopes.hpp>
#include <caramel/support/meta.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel;
using namespace caramel::db;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Domain model
// ---------------------------------------------------------------------------
struct Widget : Model<Widget> {
    static std::string table() { return "widgets"; }
    std::string name() const { return string("name"); }
    void set_name(const std::string &v) { fill("name", Value{v}); }
};

static Connection make_conn() {
    Connection conn(":memory:");
    Schema::create(conn, "widgets", [](Blueprint &t) {
        t.id();
        t.string("name");
    });
    return conn;
}

// ---------------------------------------------------------------------------
// 1. Insert fires: saving → creating → created → saved
// ---------------------------------------------------------------------------
static void test_insert_events() {
    std::cout << "--- Insert fires saving/creating/created/saved ---\n";
    ObserverBus<Widget>::clear_all();
    std::vector<std::string> log;

    ObserverBus<Widget>::on_saving  ([&](Widget &) { log.push_back("saving");   });
    ObserverBus<Widget>::on_creating([&](Widget &) { log.push_back("creating"); });
    ObserverBus<Widget>::on_created ([&](Widget &) { log.push_back("created");  });
    ObserverBus<Widget>::on_saved   ([&](Widget &) { log.push_back("saved");    });
    // updating/updated must NOT fire on insert
    ObserverBus<Widget>::on_updating([&](Widget &) { log.push_back("updating"); });
    ObserverBus<Widget>::on_updated ([&](Widget &) { log.push_back("updated");  });

    Connection conn = make_conn();
    Widget w; w.set_name("hello");
    w.save(conn);

    require(log.size() == 4, "insert: exactly 4 events");
    require(log[0] == "saving",   "insert: 1st event is saving");
    require(log[1] == "creating", "insert: 2nd event is creating");
    require(log[2] == "created",  "insert: 3rd event is created");
    require(log[3] == "saved",    "insert: 4th event is saved");

    ObserverBus<Widget>::clear_all();
}

// ---------------------------------------------------------------------------
// 2. Update fires: saving → updating → updated → saved
// ---------------------------------------------------------------------------
static void test_update_events() {
    std::cout << "--- Update fires saving/updating/updated/saved ---\n";
    ObserverBus<Widget>::clear_all();
    std::vector<std::string> log;

    ObserverBus<Widget>::on_saving  ([&](Widget &) { log.push_back("saving");   });
    ObserverBus<Widget>::on_updating([&](Widget &) { log.push_back("updating"); });
    ObserverBus<Widget>::on_updated ([&](Widget &) { log.push_back("updated");  });
    ObserverBus<Widget>::on_saved   ([&](Widget &) { log.push_back("saved");    });
    // creating/created must NOT fire on update
    ObserverBus<Widget>::on_creating([&](Widget &) { log.push_back("creating"); });
    ObserverBus<Widget>::on_created ([&](Widget &) { log.push_back("created");  });

    Connection conn = make_conn();
    Widget w; w.set_name("initial");
    w.save(conn); // insert
    log.clear();  // reset after insert

    w.set_name("changed");
    w.save(conn); // update

    require(log.size() == 4, "update: exactly 4 events");
    require(log[0] == "saving",   "update: 1st event is saving");
    require(log[1] == "updating", "update: 2nd event is updating");
    require(log[2] == "updated",  "update: 3rd event is updated");
    require(log[3] == "saved",    "update: 4th event is saved");

    ObserverBus<Widget>::clear_all();
}

// ---------------------------------------------------------------------------
// 3. Delete fires: deleting → deleted
// ---------------------------------------------------------------------------
static void test_delete_events() {
    std::cout << "--- Delete fires deleting/deleted ---\n";
    ObserverBus<Widget>::clear_all();
    std::vector<std::string> log;

    ObserverBus<Widget>::on_deleting([&](Widget &) { log.push_back("deleting"); });
    ObserverBus<Widget>::on_deleted ([&](Widget &) { log.push_back("deleted");  });

    Connection conn = make_conn();
    Widget w; w.set_name("bye");
    w.save(conn);
    log.clear(); // ignore insert events

    w.delete_(conn);

    require(log.size() == 2, "delete: exactly 2 events");
    require(log[0] == "deleting", "delete: 1st event is deleting");
    require(log[1] == "deleted",  "delete: 2nd event is deleted");

    ObserverBus<Widget>::clear_all();
}

// ---------------------------------------------------------------------------
// 4. Observer receives correct model reference (non-null, with correct state)
// ---------------------------------------------------------------------------
static void test_event_model_reference() {
    std::cout << "--- Events receive correct model reference ---\n";
    ObserverBus<Widget>::clear_all();

    std::string captured_before;
    std::string captured_after;

    ObserverBus<Widget>::on_creating([&](Widget &w) {
        captured_before = w.name(); // should be "foo" before insert
    });
    ObserverBus<Widget>::on_created([&](Widget &w) {
        captured_after = w.name(); // should still be "foo", model now exists
    });

    Connection conn = make_conn();
    Widget w; w.set_name("foo");
    w.save(conn);

    require(captured_before == "foo", "creating: name is 'foo' before insert");
    require(captured_after  == "foo", "created: name is 'foo' after insert");
    require(w.exists(),               "widget exists after save");

    ObserverBus<Widget>::clear_all();
}

// ---------------------------------------------------------------------------
// 5. Multiple hooks per event all fire
// ---------------------------------------------------------------------------
static void test_multiple_hooks() {
    std::cout << "--- Multiple hooks per event all fire ---\n";
    ObserverBus<Widget>::clear_all();
    int count = 0;

    ObserverBus<Widget>::on_saving([&](Widget &) { ++count; });
    ObserverBus<Widget>::on_saving([&](Widget &) { ++count; });
    ObserverBus<Widget>::on_saving([&](Widget &) { ++count; });

    Connection conn = make_conn();
    Widget w; w.set_name("multi");
    w.save(conn);

    require(count == 3, "three saving hooks all fired");
    ObserverBus<Widget>::clear_all();
}

// ---------------------------------------------------------------------------
// 6. clear_all() resets all hooks
// ---------------------------------------------------------------------------
static void test_clear_all() {
    std::cout << "--- clear_all() resets hooks ---\n";
    ObserverBus<Widget>::clear_all();
    int count = 0;

    ObserverBus<Widget>::on_saving([&](Widget &) { ++count; });
    ObserverBus<Widget>::on_creating([&](Widget &) { ++count; });
    ObserverBus<Widget>::clear_all();

    Connection conn = make_conn();
    Widget w; w.set_name("cleared");
    w.save(conn);

    require(count == 0, "no hooks fire after clear_all");
}

// ---------------------------------------------------------------------------
// 7. tap() helper
// ---------------------------------------------------------------------------
static void test_tap_helper() {
    std::cout << "--- tap() global helper ---\n";

    // tap returns its argument after calling the callback
    int side = 0;
    int result = caramel::tap(42, [&](int &v) { side = v; v = 99; });
    // tap passes by value - the returned value is the modified copy
    require(result == 99, "tap returns the (possibly-modified) value");
    require(side   == 42, "tap callback sees original value");

    // tap with std::string
    std::string s = caramel::tap(std::string("hello"), [](std::string &t) {
        t += " world";
    });
    require(s == "hello world", "tap with string append");

    // tap returns self — useful for fluent logging of a struct
    std::string seen_name;
    Connection conn = make_conn();
    Widget w; w.set_name("tapped");
    w.save(conn);
    Widget w2 = caramel::tap(w, [&](Widget &x) { seen_name = x.name(); });
    require(seen_name   == "tapped", "tap receives correct object");
    require(w2.name()   == "tapped", "tap returns copy of object");
    ObserverBus<Widget>::clear_all();
}

// ---------------------------------------------------------------------------
// 8. value() helper
// ---------------------------------------------------------------------------
static void test_value_helper() {
    std::cout << "--- value() helper ---\n";

    int r = caramel::value([] { return 7; });
    require(r == 7, "value() invokes lambda and returns result");

    std::string s = caramel::value([] { return std::string("ok"); });
    require(s == "ok", "value() returns string result");
}

// ---------------------------------------------------------------------------
int main() {
    test_insert_events();
    test_update_events();
    test_delete_events();
    test_event_model_reference();
    test_multiple_hooks();
    test_clear_all();
    test_tap_helper();
    test_value_helper();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
