// tests/query_builder_unit.cpp — Enhanced QueryBuilder and global scopes
//
// Covers:
//   whereIn / whereNotIn
//   whereNull / whereNotNull
//   whereBetween / whereNotBetween
//   orWhere
//   ModelBuilder::when() / unless()
//   Model global scopes: add_global_scope, without_global_scopes, find_unscoped

#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/database/migration.hpp>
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

struct Product : Model<Product> {
    static std::string table() { return "products"; }
    std::string name()   const { return string("name"); }
    int64_t price()      const { return integer("price"); }
    bool active()        const { return boolean("active"); }
    void set_name(const std::string &v) { fill("name",   Value{v}); }
    void set_price(int64_t v)           { fill("price",  Value{v}); }
    void set_active(bool v)             { fill("active", Value{v ? 1 : 0}); }
};

static Connection make_conn() {
    Connection conn(":memory:");
    Schema::create(conn, "products", [](Blueprint &t) {
        t.id();
        t.string("name");
        t.integer("price");
        t.integer("active");
    });
    // Add nullable column for NULL tests
    conn.execute("ALTER TABLE products ADD COLUMN tag TEXT");
    return conn;
}

static void seed(Connection &conn) {
    // Clear global scopes before seeding in isolated tests
    Product::clear_global_scopes();

    auto make = [&](const char *name, int64_t price, bool active, const char *tag = nullptr) {
        Product p;
        p.set_name(name); p.set_price(price); p.set_active(active);
        if (tag) p.fill("tag", Value{std::string(tag)});
        p.save(conn);
    };
    make("Alpha",  100, true,  "sale");
    make("Beta",   200, false, "sale");
    make("Gamma",  300, true,  nullptr);
    make("Delta",  400, false, nullptr);
    make("Epsilon",500, true,  "new");
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_whereIn(Connection &conn) {
    auto results = Product::query(conn)
        .whereIn("price", {Value{100}, Value{300}, Value{500}})
        .get();
    require(results.size() == 3, "whereIn: 3 results for prices 100,300,500");

    // Empty IN → 0 results
    auto empty = Product::query(conn)
        .whereIn("price", {})
        .get();
    require(empty.empty(), "whereIn: empty values → 0 results");
}

static void test_whereNotIn(Connection &conn) {
    auto results = Product::query(conn)
        .whereNotIn("price", {Value{100}, Value{200}})
        .get();
    require(results.size() == 3, "whereNotIn: 3 results (excluding 100,200)");

    // Empty NOT IN → all results
    auto all = Product::query(conn)
        .whereNotIn("price", {})
        .get();
    require(all.size() == 5, "whereNotIn: empty values → all 5 results");
}

static void test_whereNull_not_null(Connection &conn) {
    auto nulls = Product::query(conn).whereNull("tag").get();
    require(nulls.size() == 2, "whereNull: 2 products with null tag");

    auto not_nulls = Product::query(conn).whereNotNull("tag").get();
    require(not_nulls.size() == 3, "whereNotNull: 3 products with non-null tag");
}

static void test_whereBetween(Connection &conn) {
    auto results = Product::query(conn)
        .whereBetween("price", Value{150}, Value{350})
        .get();
    require(results.size() == 2, "whereBetween: 2 products in [150,350]");

    auto not_between = Product::query(conn)
        .whereNotBetween("price", Value{150}, Value{450})
        .get();
    require(not_between.size() == 2, "whereNotBetween: 2 products outside [150,450]");
}

static void test_orWhere(Connection &conn) {
    // name = Alpha OR name = Epsilon
    auto results = Product::query(conn)
        .where("name", Value{std::string("Alpha")})
        .orWhere("name", Value{std::string("Epsilon")})
        .get();
    require(results.size() == 2, "orWhere: Alpha OR Epsilon → 2 results");

    // price < 200 OR price > 400 — use explicit std::vector to avoid where/value overload ambiguity
    auto results2 = Product::query(conn)
        .where("price < ?", std::vector<Value>{Value{int64_t{200}}})
        .orWhere("price > ?", std::vector<Value>{Value{int64_t{400}}})
        .get();
    require(results2.size() == 2, "orWhere with raw cond: 2 results (price<200 OR price>400)");
}

static void test_when_unless(Connection &conn) {
    bool filter_active = true;

    auto results = Product::query(conn)
        .when(filter_active, [](auto &q) {
            q.where("active", Value{1});
        })
        .get();
    require(results.size() == 3, "when(true): active filter applied → 3 results");

    auto all_results = Product::query(conn)
        .when(false, [](auto &q) {
            q.where("active", Value{1});
        })
        .get();
    require(all_results.size() == 5, "when(false): no filter → 5 results");

    auto unless_results = Product::query(conn)
        .unless(false, [](auto &q) {
            q.where("active", Value{1});
        })
        .get();
    require(unless_results.size() == 3, "unless(false): filter applied → 3 results");

    auto unless_no_filter = Product::query(conn)
        .unless(true, [](auto &q) {
            q.where("active", Value{1});
        })
        .get();
    require(unless_no_filter.size() == 5, "unless(true): no filter → 5 results");
}

static void test_global_scopes(Connection &conn) {
    // Register a global scope that only shows active products
    Product::add_global_scope("active_only", [](auto &q) {
        q.where("active", Value{1});
    });

    // query() should auto-apply it
    auto active = Product::all(conn);
    require(active.size() == 3, "global_scope: all() returns only active (3)");

    auto queried = Product::query(conn).get();
    require(queried.size() == 3, "global_scope: query().get() returns only active (3)");

    // without_global_scopes() bypasses it
    auto all_unscoped = Product::without_global_scopes(conn).get();
    require(all_unscoped.size() == 5, "without_global_scopes: returns all 5");

    // find_unscoped() bypasses global scope
    // Test find_unscoped specifically:
    auto inactive_prods = Product::without_global_scopes(conn)
        .where("active", Value{0}).get();
    require(!inactive_prods.empty(), "without_global_scopes: can find inactive products");
    int64_t inactive_id = inactive_prods[0].id();

    // find() with global scope → returns nullopt for inactive product
    auto found_scoped = Product::find(conn, inactive_id);
    require(!found_scoped.has_value(), "find with scope: inactive product not found");

    // find_unscoped() bypasses scope → returns the inactive product
    auto found_unscoped = Product::find_unscoped(conn, inactive_id);
    require(found_unscoped.has_value(), "find_unscoped: finds inactive product");
    require(found_unscoped->active() == false, "find_unscoped: found product is inactive");

    // Add second scope
    Product::add_global_scope("cheap_only", [](auto &q) {
        q.whereBetween("price", Value{0}, Value{300});
    });
    auto both = Product::all(conn);
    require(both.size() == 2, "two global scopes: active + price<=300 → 2 results");

    // without_global_scope(name) bypasses only the named one
    auto no_price_scope = Product::without_global_scope("cheap_only", conn).get();
    require(no_price_scope.size() == 3, "without_global_scope(name): only active scope → 3");

    // remove_global_scope
    Product::remove_global_scope("cheap_only");
    Product::remove_global_scope("active_only");
    auto after_remove = Product::all(conn);
    require(after_remove.size() == 5, "remove_global_scope: all scopes removed → 5");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== QueryBuilder and global scope tests ===\n";

    Connection conn = make_conn();
    seed(conn);

    test_whereIn(conn);
    test_whereNotIn(conn);
    test_whereNull_not_null(conn);
    test_whereBetween(conn);
    test_orWhere(conn);
    test_when_unless(conn);
    test_global_scopes(conn);

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
