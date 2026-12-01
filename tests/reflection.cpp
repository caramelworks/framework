// tests/reflection.cpp — unit tests for caramel::meta reflection utilities
#include <caramel/support/meta.hpp>
#include <caramel/database/model.hpp>
#include <caramel/database/connection.hpp>
#include <iostream>
#include <string>
#include <string_view>
#include <tuple>

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

using namespace caramel;
using namespace caramel::meta;

// ---------------------------------------------------------------------------
// type_name tests
// ---------------------------------------------------------------------------
static void test_type_name() {
    std::cout << "--- type_name ---\n";
    auto n_int    = type_name<int>();
    auto n_string = type_name<std::string>();
    auto n_double = type_name<double>();

    require(!n_int.empty(), "type_name<int> not empty");
    require(n_int.find("int") != std::string_view::npos, "type_name<int> contains 'int'");
    require(!n_string.empty(), "type_name<std::string> not empty");
    require(!n_double.empty(), "type_name<double> not empty");
}

// ---------------------------------------------------------------------------
// FunctionTraits tests
// ---------------------------------------------------------------------------
static int free_fn(double, const std::string &) { return 0; }

static void test_function_traits() {
    std::cout << "--- FunctionTraits ---\n";

    // Free function
    using Traits = FunctionTraits<decltype(free_fn)>;
    static_assert(Traits::arity == 2, "free function arity");
    static_assert(std::is_same_v<Traits::return_type, int>, "return type int");
    static_assert(std::is_same_v<Traits::arg<0>, double>, "arg 0 is double");
    require(Traits::arity == 2, "free function arity == 2");
    require(std::is_same_v<Traits::return_type, int>, "return_type is int");

    // Lambda
    auto lam = [](int, bool) -> std::string { return ""; };
    using LTraits = FunctionTraits<decltype(lam)>;
    static_assert(LTraits::arity == 2, "lambda arity");
    static_assert(std::is_same_v<LTraits::return_type, std::string>, "lambda return_type");
    require(LTraits::arity == 2, "lambda arity == 2");
    require(std::is_same_v<LTraits::return_type, std::string>, "lambda return_type is string");
}

// ---------------------------------------------------------------------------
// ColumnDescriptor + has_columns tests
// ---------------------------------------------------------------------------
struct NoColumns : db::Model<NoColumns> {
    static std::string table() { return "no_cols"; }
};

struct WithColumns : db::Model<WithColumns> {
    static std::string table() { return "with_cols"; }
    static constexpr auto columns = meta::columns(
        meta::column<std::string>("name"),
        meta::column<int64_t>("age"),
        meta::column<bool>("active")
    );
};

static void test_column_descriptors() {
    std::cout << "--- ColumnDescriptor ---\n";

    require(!has_columns<NoColumns>, "no columns detected for NoColumns");
    require( has_columns<WithColumns>, "columns detected for WithColumns");

    auto names = meta::column_names<NoColumns>();
    require(names.empty(), "column_names<NoColumns> is empty");

    auto wnames = meta::column_names<WithColumns>();
    require(wnames.size() == 3, "WithColumns has 3 columns");
    require(wnames[0] == "name",   "column 0 is 'name'");
    require(wnames[1] == "age",    "column 1 is 'age'");
    require(wnames[2] == "active", "column 2 is 'active'");

    // Verify column value_types
    using Cols = std::decay_t<decltype(WithColumns::columns)>;
    static_assert(std::is_same_v<std::tuple_element_t<0, Cols>::value_type, std::string>, "col 0 type");
    static_assert(std::is_same_v<std::tuple_element_t<1, Cols>::value_type, int64_t>,     "col 1 type");
    static_assert(std::is_same_v<std::tuple_element_t<2, Cols>::value_type, bool>,        "col 2 type");
    require(true, "column value_types verified at compile time");
}

// ---------------------------------------------------------------------------
// reflect<M>() / ClassInfo tests
// ---------------------------------------------------------------------------
static void test_reflect() {
    std::cout << "--- reflect ---\n";

    auto info = reflect<WithColumns>();
    require(!info.class_name.empty(), "class_name not empty");
    require(info.class_name.find("WithColumns") != std::string_view::npos, "class_name contains 'WithColumns'");
    require(info.col_names.size() == 3, "ClassInfo has 3 columns");
    require(info.has_column("age"), "has_column('age')");
    require(!info.has_column("missing"), "!has_column('missing')");
}

// ---------------------------------------------------------------------------
// json_encode tests
// ---------------------------------------------------------------------------
static void test_json_encode() {
    std::cout << "--- json_encode ---\n";

    require(json_encode(nullptr) == "null", "null -> null");
    require(json_encode(true) == "true", "bool true");
    require(json_encode(false) == "false", "bool false");
    require(json_encode(int64_t(42)) == "42", "int 42");
    require(json_encode(int64_t(-7)) == "-7", "int -7");
    require(json_encode(std::string("hello")) == "\"hello\"", "string hello");
    require(json_encode(std::string("a\"b\\c")) == "\"a\\\"b\\\\c\"", "string with escapes");
    require(json_encode(std::string("line\nnewline")) == "\"line\\nnewline\"", "string with newline");
    require(json_encode(1.5) == "1.5", "double 1.5");
    require(json_encode(0.0) == "0.0", "double 0.0");
}

// ---------------------------------------------------------------------------
// Model::to_json / to_array tests (use in-memory SQLite connection)
// ---------------------------------------------------------------------------
static void test_model_serialization() {
    std::cout << "--- Model::to_json / to_array ---\n";

    db::Connection conn(":memory:");
    conn.execute("CREATE TABLE users (id INTEGER PRIMARY KEY, name TEXT, age INTEGER)");
    conn.execute("INSERT INTO users VALUES (1, 'Alice', 30)");

    struct User : db::Model<User> {
        static std::string table() { return "users"; }
    };

    auto u = User::find(conn, 1);
    require(u.has_value(), "user found");

    auto arr = u->to_array();
    require(arr.count("name") > 0, "to_array has 'name'");
    require(arr.at("name") == "\"Alice\"", "to_array name == \"Alice\"");
    require(arr.at("age") == "30", "to_array age == 30");

    auto json = u->to_json();
    require(!json.empty(), "to_json not empty");
    require(json.front() == '{' && json.back() == '}', "to_json is object");
    require(json.find("\"Alice\"") != std::string::npos, "to_json contains Alice");
    require(json.find("\"name\"") != std::string::npos, "to_json has 'name' key");
}

int main() {
    test_type_name();
    test_function_traits();
    test_column_descriptors();
    test_reflect();
    test_json_encode();
    test_model_serialization();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
