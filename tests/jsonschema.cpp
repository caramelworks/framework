// tests/jsonschema.cpp — unit tests for caramel::json (parse, serialize, schema)
#include <caramel/support/json.hpp>
#include <iostream>
#include <string>

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

using namespace caramel::json;

// ---------------------------------------------------------------------------
// Parse tests
// ---------------------------------------------------------------------------
static void test_parse() {
    std::cout << "--- parse ---\n";

    auto v_null = parse("null");
    require(v_null.is_null(), "null parses as null");

    auto v_true = parse("true");
    require(v_true.is_bool() && v_true.as_bool(), "true parses as bool true");

    auto v_false = parse("false");
    require(v_false.is_bool() && !v_false.as_bool(), "false parses as bool false");

    auto v_int = parse("42");
    require(v_int.is_number() && v_int.as_int() == 42, "42 parses as number");

    auto v_neg = parse("-7");
    require(v_neg.is_number() && v_neg.as_int() == -7, "-7 parses");

    auto v_float = parse("3.14");
    require(v_float.is_number() && v_float.as_number() > 3.13, "3.14 parses as float");

    auto v_str = parse("\"hello world\"");
    require(v_str.is_string() && v_str.as_string() == "hello world", "string parses");

    auto v_esc = parse("\"line\\nnewline\"");
    require(v_esc.is_string() && v_esc.as_string() == "line\nnewline", "escape sequences");

    auto v_arr = parse("[1,2,3]");
    require(v_arr.is_array() && v_arr.size() == 3, "array parses");
    require(v_arr[0].as_int() == 1, "array[0] == 1");
    require(v_arr[2].as_int() == 3, "array[2] == 3");

    auto v_obj = parse(R"({"name":"Alice","age":30})");
    require(v_obj.is_object(), "object parses");
    require(v_obj["name"].as_string() == "Alice", "object name == Alice");
    require(v_obj["age"].as_int() == 30, "object age == 30");

    auto v_nested = parse(R"({"user":{"id":1,"roles":["admin","user"]}})");
    require(v_nested["user"]["id"].as_int() == 1, "nested object");
    require(v_nested["user"]["roles"][0].as_string() == "admin", "nested array");

    // Error cases
    bool threw = false;
    try { parse("invalid"); } catch (const std::runtime_error &) { threw = true; }
    require(threw, "parse('invalid') throws");

    threw = false;
    try { parse("{\"a\":1} extra"); } catch (const std::runtime_error &) { threw = true; }
    require(threw, "trailing data throws");
}

// ---------------------------------------------------------------------------
// Serialize tests
// ---------------------------------------------------------------------------
static void test_serialize() {
    std::cout << "--- serialize ---\n";

    require(serialize(JsonValue()) == "null", "null serializes");
    require(serialize(JsonValue(true)) == "true", "bool true serializes");
    require(serialize(JsonValue(false)) == "false", "bool false serializes");
    require(serialize(JsonValue(42)) == "42", "int 42 serializes");
    require(serialize(JsonValue(3.14)).find("3.14") != std::string::npos, "float serializes");
    require(serialize(JsonValue("hello")) == "\"hello\"", "string serializes");
    require(serialize(JsonValue("a\"b")) == "\"a\\\"b\"", "string with quote serializes");

    JsonArray arr;
    arr.push_back(JsonValue(1));
    arr.push_back(JsonValue("two"));
    arr.push_back(JsonValue(true));
    std::string arr_s = serialize(JsonValue(arr));
    require(arr_s == "[1,\"two\",true]", "array serializes");

    JsonObject obj;
    obj["name"] = JsonValue("Bob");
    obj["age"]  = JsonValue(25);
    std::string obj_s = serialize(JsonValue(obj));
    require(obj_s.find("\"name\"") != std::string::npos, "object key serializes");
    require(obj_s.find("\"Bob\"") != std::string::npos, "object string value serializes");

    // Round-trip
    std::string src = R"({"x":1,"y":[2,3]})";
    auto rt = parse(src);
    std::string out = serialize(rt);
    auto rt2 = parse(out);
    require(rt2["x"].as_int() == 1, "round-trip object x");
    require(rt2["y"][0].as_int() == 2, "round-trip array element");
}

// ---------------------------------------------------------------------------
// JsonSchema tests
// ---------------------------------------------------------------------------
static void test_schema_primitives() {
    std::cout << "--- schema: primitives ---\n";

    auto s_str = JsonSchema::string_();
    require(s_str.valid(JsonValue("hello")), "string schema accepts string");
    require(!s_str.valid(JsonValue(42)), "string schema rejects number");
    require(!s_str.valid(JsonValue()), "string schema rejects null");

    auto s_num = JsonSchema::number();
    require(s_num.valid(JsonValue(3.14)), "number schema accepts float");
    require(s_num.valid(JsonValue(0)), "number schema accepts 0");
    require(!s_num.valid(JsonValue("3")), "number schema rejects string");

    auto s_int = JsonSchema::integer_();
    require(s_int.valid(JsonValue(5)), "integer schema accepts 5");
    require(!s_int.valid(JsonValue(5.5)), "integer schema rejects 5.5");

    auto s_bool = JsonSchema::boolean();
    require(s_bool.valid(JsonValue(true)), "boolean schema accepts true");
    require(!s_bool.valid(JsonValue(1)), "boolean schema rejects 1");

    auto s_null = JsonSchema::null_();
    require(s_null.valid(JsonValue()), "null schema accepts null");
    require(!s_null.valid(JsonValue("x")), "null schema rejects string");

    auto s_any = JsonSchema::any();
    require(s_any.valid(JsonValue(42)), "any schema accepts number");
    require(s_any.valid(JsonValue("x")), "any schema accepts string");
    require(s_any.valid(JsonValue()), "any schema accepts null");
}

static void test_schema_string_constraints() {
    std::cout << "--- schema: string constraints ---\n";

    auto s = JsonSchema::string_().min_length(3).max_length(10);
    require(s.valid(JsonValue("abc")), "min_length 3 accepts 'abc'");
    require(!s.valid(JsonValue("ab")), "min_length 3 rejects 'ab'");
    require(!s.valid(JsonValue("abcdefghijk")), "max_length 10 rejects 11-char string");

    auto s_enum = JsonSchema::string_().enum_values({"red","green","blue"});
    require(s_enum.valid(JsonValue("red")), "enum accepts 'red'");
    require(!s_enum.valid(JsonValue("yellow")), "enum rejects 'yellow'");
}

static void test_schema_number_constraints() {
    std::cout << "--- schema: number constraints ---\n";

    auto s = JsonSchema::number().minimum(0).maximum(100);
    require(s.valid(JsonValue(50)), "within range");
    require(!s.valid(JsonValue(-1)), "below minimum");
    require(!s.valid(JsonValue(101)), "above maximum");
    require(s.valid(JsonValue(0)), "at minimum boundary");
    require(s.valid(JsonValue(100)), "at maximum boundary");
}

static void test_schema_object() {
    std::cout << "--- schema: object ---\n";

    auto s = JsonSchema::object()
        .property("name", JsonSchema::string_(), true)
        .property("age",  JsonSchema::integer_().minimum(0))
        .property("email", JsonSchema::string_())
        .additional_properties(false);

    auto ok = parse(R"({"name":"Alice","age":30,"email":"a@b.com"})");
    require(s.valid(ok), "valid object passes");

    auto missing_required = parse(R"({"age":30})");
    require(!s.valid(missing_required), "missing required field fails");

    auto extra = parse(R"({"name":"Alice","extra":"bad"})");
    require(!s.valid(extra), "extra property fails when additionalProperties=false");

    auto bad_age = parse(R"({"name":"Alice","age":-1})");
    require(!s.valid(bad_age), "age below minimum fails");

    // Nullable property
    auto s2 = JsonSchema::object()
        .property("note", JsonSchema::string_().nullable());
    auto null_note = parse(R"({"note":null})");
    require(s2.valid(null_note), "nullable property accepts null");
}

static void test_schema_array() {
    std::cout << "--- schema: array ---\n";

    auto s = JsonSchema::array()
        .items(JsonSchema::integer_())
        .min_items(1)
        .max_items(5);

    require(s.valid(parse("[1,2,3]")), "valid int array passes");
    require(!s.valid(parse("[]")), "empty array fails min_items=1");
    require(!s.valid(parse("[1,2,3,4,5,6]")), "long array fails max_items=5");
    require(!s.valid(parse("[1,\"two\",3]")), "string in int array fails");
}

static void test_schema_to_json() {
    std::cout << "--- schema: to_json ---\n";

    auto s = JsonSchema::object()
        .title("User")
        .description("A user object")
        .property("name", JsonSchema::string_().min_length(1), true)
        .property("age",  JsonSchema::integer_().minimum(0).maximum(150))
        .additional_properties(false);

    auto json_rep = s.to_json();
    require(json_rep.is_object(), "schema.to_json() returns object");
    require(json_rep.has("type"), "schema has type");
    require(json_rep["type"].as_string() == "object", "schema type is 'object'");
    require(json_rep.has("title"), "schema has title");
    require(json_rep["title"].as_string() == "User", "schema title is 'User'");
    require(json_rep.has("properties"), "schema has properties");
    require(json_rep.has("required"), "schema has required");

    auto s_str = serialize(json_rep);
    require(!s_str.empty(), "schema serializes to non-empty string");
    require(s_str.find("\"type\"") != std::string::npos, "serialized schema has type key");
}

int main() {
    test_parse();
    test_serialize();
    test_schema_primitives();
    test_schema_string_constraints();
    test_schema_number_constraints();
    test_schema_object();
    test_schema_array();
    test_schema_to_json();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
