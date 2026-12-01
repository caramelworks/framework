// tests/api_resource_unit.cpp — JsonResource and ResourceCollection
//
// Tests:
//   - Single JsonResource serializes to {"data": {...}}
//   - ResourceCollection serializes to {"data": [...]}
//   - Nested/null fields
//   - to_json() returns bare object (no wrapper)
//   - collection() factory from vector of models

#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/http/resource.hpp>
#include <caramel/support/json.hpp>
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
    std::string name()  const { return string("name"); }
    double price()      const { return real("price"); }
    bool active()       const { return boolean("active"); }
    void set_name(const std::string &v) { fill("name",   Value{v}); }
    void set_price(double v)            { fill("price",  Value{v}); }
    void set_active(bool v)             { fill("active", Value{v ? 1 : 0}); }
};

// ---------------------------------------------------------------------------
// Resource definitions
// ---------------------------------------------------------------------------

struct ProductResource : JsonResource<ProductResource> {
    explicit ProductResource(Product m) : model(std::move(m)) {}

    json::JsonValue to_array() const {
        return json::JsonObject{
            {"id",     json::JsonValue{model.id()}},
            {"name",   json::JsonValue{model.name()}},
            {"price",  json::JsonValue{model.price()}},
            {"active", json::JsonValue{model.active()}},
        };
    }

    Product model;
};

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_single_resource() {
    Connection conn(":memory:");
    Schema::create(conn, "products", [](Blueprint &t) {
        t.id();
        t.string("name");
        t.real("price");
        t.integer("active");
    });

    Product p;
    p.set_name("Widget"); p.set_price(9.99); p.set_active(true);
    p.save(conn);

    ProductResource res{p};

    // to_json() returns bare object
    auto bare = res.to_json();
    require(bare.is_object(), "to_json: returns object");
    require(bare.has("id"),    "to_json: has id key");
    require(bare.has("name"),  "to_json: has name key");
    require(bare["name"].as_string() == "Widget", "to_json: name value correct");
    require(bare["price"].as_number() == 9.99, "to_json: price value correct");
    require(bare["active"].as_bool() == true, "to_json: active value correct");

    // to_response() wraps in {"data": {...}}
    auto resp = res.to_response();
    require(resp.status == 200, "to_response: HTTP 200");
    require(resp.content_type == "application/json", "to_response: content-type");

    auto parsed = json::parse(resp.body);
    require(parsed.has("data"), "to_response: has data wrapper");
    auto &data = parsed["data"];
    require(data["name"].as_string() == "Widget", "to_response: nested name correct");
}

static void test_collection() {
    Connection conn(":memory:");
    Schema::create(conn, "products", [](Blueprint &t) {
        t.id(); t.string("name"); t.real("price"); t.integer("active");
    });

    Product p1; p1.set_name("Alpha"); p1.set_price(1.0); p1.set_active(true);  p1.save(conn);
    Product p2; p2.set_name("Beta");  p2.set_price(2.0); p2.set_active(false); p2.save(conn);
    Product p3; p3.set_name("Gamma"); p3.set_price(3.0); p3.set_active(true);  p3.save(conn);

    auto products = Product::query(conn).get();

    // Build collection via factory
    auto coll = ProductResource::collection(products);
    auto resp = coll.to_response();

    require(resp.status == 200, "collection to_response: HTTP 200");
    require(resp.content_type == "application/json", "collection: content-type");

    auto parsed = json::parse(resp.body);
    require(parsed.has("data"), "collection: has data key");
    require(parsed["data"].is_array(), "collection: data is array");
    require(parsed["data"].size() == 3, "collection: 3 items");
    require(parsed["data"][0]["name"].as_string() == "Alpha", "collection: first item name");
    require(parsed["data"][1]["name"].as_string() == "Beta",  "collection: second item name");
    require(parsed["data"][2]["name"].as_string() == "Gamma", "collection: third item name");

    // Empty collection
    std::vector<Product> empty;
    auto empty_coll = ProductResource::collection(empty);
    auto empty_resp = empty_coll.to_response();
    auto empty_parsed = json::parse(empty_resp.body);
    require(empty_parsed["data"].size() == 0, "collection: empty data array");

    // Custom status code
    auto created_resp = ProductResource{p1}.to_response(201);
    require(created_resp.status == 201, "to_response: custom status 201");
}

static void test_request_helpers() {
    // wants_json
    Request req;
    req.headers["accept"] = "application/json";
    require(req.wants_json(),   "wants_json: true for application/json Accept");
    require(req.expects_json(), "expects_json: true when wants_json");

    Request req2;
    req2.headers["accept"] = "text/html";
    require(!req2.wants_json(), "wants_json: false for text/html Accept");

    // ajax
    Request req3;
    req3.headers["x-requested-with"] = "XMLHttpRequest";
    require(req3.ajax(), "ajax: true for XMLHttpRequest");

    Request req4;
    require(!req4.ajax(), "ajax: false when header absent");

    // expects_json with JSON body content-type
    Request req5;
    req5.headers["content-type"] = "application/json";
    req5.body = "{}";
    require(req5.is_json(),      "is_json: true for JSON content-type");
    require(req5.expects_json(), "expects_json: true when body is JSON");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== API Resource and Request helper tests ===\n";
    test_single_resource();
    test_collection();
    test_request_helpers();
    std::cout << "\nResult: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
