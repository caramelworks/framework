// tests/model_helpers_unit.cpp
//
// Covers:
//   Model::replicate()
//   Model::only() / except()
//   Model::increment() / decrement()
//   Model::is_dirty() / is_clean()
//   Route::any() / Route::match()

#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/http.hpp>
#include <iostream>
#include <string>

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
    std::string name()  const { return string("name"); }
    int64_t stock()     const { return integer("stock"); }
    int64_t price()     const { return integer("price"); }
    void set_name(const std::string &v) { fill("name",  Value{v}); }
    void set_stock(int64_t v)           { fill("stock", Value{v}); }
    void set_price(int64_t v)           { fill("price", Value{v}); }
};

static Connection make_conn() {
    Connection conn(":memory:");
    Schema::create(conn, "widgets", [](Blueprint &t) {
        t.id();
        t.string("name");
        t.integer("stock");
        t.integer("price");
    });
    return conn;
}

static Widget make_widget(Connection &conn,
                           const char *name, int64_t stock, int64_t price) {
    Widget w;
    w.set_name(name); w.set_stock(stock); w.set_price(price);
    w.save(conn);
    return w;
}

// ---------------------------------------------------------------------------
// Tests: is_dirty / is_clean
// ---------------------------------------------------------------------------
static void test_dirty_clean() {
    std::cout << "--- is_dirty / is_clean ---\n";

    Connection conn = make_conn();
    Widget w = make_widget(conn, "Gear", 10, 500);

    // After save, model is clean
    require(!w.is_dirty(),         "clean after save: is_dirty() == false");
    require( w.is_clean(),         "clean after save: is_clean() == true");
    require( w.is_clean("stock"),  "clean col 'stock' after save");

    // fill() marks dirty
    w.fill("stock", Value{int64_t{20}});
    require( w.is_dirty(),         "dirty after fill");
    require( w.is_dirty("stock"),  "stock dirty after fill");
    require(!w.is_dirty("price"),  "price still clean");
    require(!w.is_clean(),         "is_clean() == false when dirty");
    require(!w.is_clean("stock"),  "is_clean(stock) == false when dirty");
    require( w.is_clean("price"),  "is_clean(price) == true (untouched)");

    // save() clears dirty
    w.save(conn);
    require(!w.is_dirty(), "clean again after save");
    require( w.is_clean(), "is_clean() after save");
}

// ---------------------------------------------------------------------------
// Tests: replicate
// ---------------------------------------------------------------------------
static void test_replicate() {
    std::cout << "--- replicate ---\n";

    Connection conn = make_conn();
    Widget orig = make_widget(conn, "Bolt", 50, 200);

    Widget copy = orig.replicate();

    // copy is not persisted
    require(!copy.exists(),             "replicate: copy is not persisted");
    // copy has same attributes (but no pk)
    require(copy.name()  == "Bolt",     "replicate: name copied");
    require(copy.stock() == 50,         "replicate: stock copied");
    require(copy.price() == 200,        "replicate: price copied");
    // copy has no id (pk absent)
    bool has_id = false;
    try { copy.id(); has_id = true; } catch (...) {}
    // id() throws out_of_range when pk attr absent
    require(!has_id, "replicate: no id attribute in copy");

    // saving the copy creates a new row
    copy.set_name("Bolt-Copy");
    copy.save(conn);
    require(copy.exists(), "replicate: saved copy is persisted");
    require(copy.id() != orig.id(), "replicate: copy gets a different id");

    auto all = Widget::query(conn).get();
    require(all.size() == 2, "replicate: DB now has 2 rows");
}

// ---------------------------------------------------------------------------
// Tests: only / except
// ---------------------------------------------------------------------------
static void test_only_except() {
    std::cout << "--- only / except ---\n";

    Connection conn = make_conn();
    Widget w = make_widget(conn, "Spring", 100, 300);

    auto subset = w.only({"name", "stock"});
    require(subset.size() == 2,            "only: 2 keys returned");
    require(subset.count("name")  > 0,     "only: has 'name'");
    require(subset.count("stock") > 0,     "only: has 'stock'");
    require(subset.count("price") == 0,    "only: 'price' excluded");

    // only with unknown key
    auto partial = w.only({"name", "nonexistent"});
    require(partial.size() == 1,           "only: unknown key silently skipped");

    auto without = w.except({"id", "price"});
    require(without.count("id")    == 0,   "except: 'id' excluded");
    require(without.count("price") == 0,   "except: 'price' excluded");
    require(without.count("name")  > 0,    "except: 'name' present");
    require(without.count("stock") > 0,    "except: 'stock' present");
}

// ---------------------------------------------------------------------------
// Tests: increment / decrement
// ---------------------------------------------------------------------------
static void test_increment_decrement() {
    std::cout << "--- increment / decrement ---\n";

    Connection conn = make_conn();
    Widget w = make_widget(conn, "Nut", 10, 100);

    w.increment(conn, "stock");
    require(w.stock() == 11, "increment(1): stock == 11");

    w.increment(conn, "stock", 5);
    require(w.stock() == 16, "increment(5): stock == 16");

    w.decrement(conn, "stock", 3);
    require(w.stock() == 13, "decrement(3): stock == 13");

    w.decrement(conn, "stock");
    require(w.stock() == 12, "decrement(1): stock == 12");

    // Verify DB actually updated
    auto fresh = Widget::find(conn, w.id());
    require(fresh.has_value(),     "increment/decrement: row still exists");
    require(fresh->stock() == 12,  "increment/decrement: DB value == 12");

    // increment does not mark dirty
    require(!w.is_dirty(), "increment: model stays clean after increment");
}

// ---------------------------------------------------------------------------
// Tests: Route::any / Route::match
// ---------------------------------------------------------------------------
static void test_any_match() {
    std::cout << "--- Route::any / Route::match ---\n";

    // any() registers 5 methods
    {
        Application app;
        app.any("/ping", [](const Request &) { return Response{"pong"}; });
        auto routes = app.routes();
        require(routes.size() == 5, "any(): 5 routes registered");
        // verify all 5 methods present
        std::set<std::string> methods;
        for (const auto &r : routes) methods.insert(r.method);
        require(methods.count("GET")    > 0, "any(): GET registered");
        require(methods.count("POST")   > 0, "any(): POST registered");
        require(methods.count("PUT")    > 0, "any(): PUT registered");
        require(methods.count("PATCH")  > 0, "any(): PATCH registered");
        require(methods.count("DELETE") > 0, "any(): DELETE registered");
    }

    // match() registers only the specified methods
    {
        Application app;
        app.match({"GET", "POST"}, "/form",
                  [](const Request &) { return Response{"ok"}; });
        auto routes = app.routes();
        require(routes.size() == 2, "match(GET,POST): 2 routes registered");
        std::set<std::string> methods;
        for (const auto &r : routes) methods.insert(r.method);
        require(methods.count("GET")  > 0, "match: GET registered");
        require(methods.count("POST") > 0, "match: POST registered");
        require(methods.count("PUT")  == 0, "match: PUT not registered");
    }

    // match() is case-insensitive
    {
        Application app;
        app.match({"get", "delete"}, "/res",
                  [](const Request &) { return Response{"ok"}; });
        auto routes = app.routes();
        require(routes.size() == 2, "match(lowercase): 2 routes registered");
        std::set<std::string> methods;
        for (const auto &r : routes) methods.insert(r.method);
        require(methods.count("GET")    > 0, "match(lowercase): GET registered");
        require(methods.count("DELETE") > 0, "match(lowercase): DELETE registered");
    }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== Model helpers and Route::any/match tests ===\n";

    test_dirty_clean();
    test_replicate();
    test_only_except();
    test_increment_decrement();
    test_any_match();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
