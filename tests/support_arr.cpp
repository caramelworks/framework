#include <caramel/support/arr.hpp>
#include <caramel/support/str.hpp>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

using StrMap = Arr::StrMap;
using StrVec = Arr::StrVec;

static void test_get_has_set_forget() {
    std::cout << "--- Arr get/has/set/forget ---\n";
    StrMap m;
    Arr::set(m, "name", "Alice");
    require(Arr::has(m, "name"),             "has existing key");
    require(!Arr::has(m, "missing"),         "has missing key → false");
    require(Arr::get(m, "name") == "Alice",  "get existing key");
    require(Arr::get(m, "x", "def") == "def","get missing with default");
    require(Arr::forget(m, "name"),          "forget returns true");
    require(!Arr::has(m, "name"),            "key gone after forget");
    require(!Arr::forget(m, "gone"),         "forget missing returns false");
}

static void test_only_except() {
    std::cout << "--- Arr only/except ---\n";
    StrMap m{{"a","1"},{"b","2"},{"c","3"}};
    auto o = Arr::only(m, {"a","c"});
    require(o.size() == 2,            "only: 2 keys");
    require(o.count("a") && o.count("c"), "only: correct keys");
    require(!o.count("b"),            "only: excluded key absent");

    auto e = Arr::except(m, {"b"});
    require(e.size() == 2,            "except: 2 keys");
    require(!e.count("b"),            "except: excluded key absent");
    require(e.count("a") && e.count("c"), "except: remaining keys present");
}

static void test_flatten() {
    std::cout << "--- Arr::flatten ---\n";
    std::vector<std::vector<int>> nested{{1,2},{3},{4,5,6}};
    auto flat = Arr::flatten(nested);
    require(flat.size() == 6,       "flatten: 6 elements");
    require(flat[0] == 1,           "flatten: first");
    require(flat[5] == 6,           "flatten: last");

    std::vector<std::vector<int>> empty{};
    require(Arr::flatten(empty).empty(), "flatten empty");
}

static void test_first_last() {
    std::cout << "--- Arr::first / last ---\n";
    std::vector<int> v{1,2,3,4,5};
    require(Arr::first(v).value() == 1,      "first no pred");
    require(Arr::last(v).value() == 5,       "last no pred");
    require(Arr::first(v,[](int x){return x > 3;}).value() == 4, "first with pred");
    require(Arr::last(v, [](int x){return x < 3;}).value() == 2, "last with pred");
    require(!Arr::first(v,[](int x){return x > 10;}).has_value(), "first no match → nullopt");
    require(!Arr::last(v, [](int x){return x > 10;}).has_value(), "last no match → nullopt");

    std::vector<int> empty;
    require(!Arr::first(empty).has_value(), "first empty → nullopt");
    require(!Arr::last(empty).has_value(),  "last empty → nullopt");
}

static void test_wrap() {
    std::cout << "--- Arr::wrap ---\n";
    auto w = Arr::wrap(42);
    require(w.size() == 1 && w[0] == 42, "wrap scalar");
    std::vector<int> v{1,2,3};
    auto wv = Arr::wrap(v);
    require(wv == v, "wrap vector is identity");
}

static void test_pluck() {
    std::cout << "--- Arr::pluck ---\n";
    std::vector<StrMap> rows{
        {{"name","Alice"},{"age","30"}},
        {{"name","Bob"},  {"age","25"}},
        {{"age","40"}}   // no name
    };
    auto names = Arr::pluck(rows, "name");
    require(names.size() == 2,          "pluck: 2 matches");
    require(names[0] == "Alice",        "pluck: first");
    require(names[1] == "Bob",          "pluck: second");
}

static void test_where() {
    std::cout << "--- Arr::where ---\n";
    std::vector<StrMap> rows{
        {{"role","admin"},{"name","Alice"}},
        {{"role","user"}, {"name","Bob"}},
        {{"role","admin"},{"name","Charlie"}}
    };
    auto admins = Arr::where(rows, "role", "admin");
    require(admins.size() == 2, "where: 2 admins");
    require(admins[0].at("name") == "Alice",   "where: first admin");
    require(admins[1].at("name") == "Charlie", "where: second admin");
}

static void test_sort_by() {
    std::cout << "--- Arr::sort_by ---\n";
    std::vector<std::string> v{"banana","apple","cherry","date"};
    auto sorted = Arr::sort_by(v, [](const std::string &s){ return s; });
    require(sorted[0] == "apple",  "sort_by: first");
    require(sorted[3] == "date",   "sort_by: last");

    std::vector<int> nums{3,1,4,1,5,9,2,6};
    auto ns = Arr::sort_by(nums, [](int x){ return x; });
    require(ns[0] == 1 && ns.back() == 9, "sort_by ints");
}

static void test_unique() {
    std::cout << "--- Arr::unique ---\n";
    std::vector<int> v{1,2,3,2,4,1,5};
    auto u = Arr::unique(v);
    require(u.size() == 5, "unique: 5 distinct");
    require(u[0] == 1,     "unique: order preserved (first)");
    require(u[1] == 2,     "unique: order preserved (second)");

    std::vector<std::string> sv{"a","b","a","c"};
    auto su = Arr::unique(sv);
    require(su.size() == 3, "unique strings: 3");
}

static void test_chunk() {
    std::cout << "--- Arr::chunk ---\n";
    std::vector<int> v{1,2,3,4,5,6,7};
    auto chunks = Arr::chunk(v, 3);
    require(chunks.size() == 3,            "chunk: 3 chunks");
    require(chunks[0].size() == 3,         "chunk[0] has 3");
    require(chunks[1].size() == 3,         "chunk[1] has 3");
    require(chunks[2].size() == 1,         "chunk[2] has 1 (remainder)");
    require(chunks[0][0] == 1,             "chunk[0][0]");
    require(chunks[2][0] == 7,             "chunk[2][0]");

    bool threw = false;
    try { Arr::chunk(v, 0); } catch (const std::invalid_argument &) { threw = true; }
    require(threw, "chunk size=0 throws");
}

static void test_uuid4() {
    std::cout << "--- str::uuid4 ---\n";
    auto u1 = str::uuid4();
    auto u2 = str::uuid4();
    require(u1.size() == 36, "uuid4 length 36");
    require(str::is_uuid(u1), "uuid4 passes is_uuid");
    require(u1 != u2,         "two uuid4s differ");
    // Check version bit
    require(u1[14] == '4',    "version digit is 4");
    // Check variant bits (y = 8,9,a,b)
    char y = u1[19];
    require(y == '8' || y == '9' || y == 'a' || y == 'b', "variant bits correct");
}

static void test_is_uuid() {
    std::cout << "--- str::is_uuid ---\n";
    require(str::is_uuid("550e8400-e29b-41d4-a716-446655440000"), "valid UUID");
    require(!str::is_uuid("not-a-uuid"),           "short invalid");
    require(!str::is_uuid("550e8400-e29b-41d4-a716-44665544000g"), "bad char");
    require(!str::is_uuid("550e8400e29b41d4a716446655440000"),    "no dashes");
}

static void test_dot_undot() {
    std::cout << "--- Arr::dot / undot_get ---\n";
    StrMap nested;
    nested["name"]  = "Alice";
    nested["score"] = "100";
    // dot() on a flat map just returns it unchanged (no nesting to flatten)
    auto flat = Arr::dot(nested);
    require(flat.count("name") > 0,  "dot: name key present");
    require(flat.at("name") == "Alice", "dot: name value");

    // undot_get with dot notation returns the value
    require(Arr::undot_get(flat, "name") == "Alice", "undot_get: name");
    require(Arr::undot_get(flat, "missing") == "",   "undot_get: missing returns empty");
}

static void test_from_pairs() {
    std::cout << "--- Arr::from_pairs ---\n";
    std::vector<std::pair<std::string, std::string>> pairs{
        {"a", "1"}, {"b", "2"}, {"c", "3"}
    };
    auto m = Arr::from_pairs(pairs);
    require(m.size() == 3,       "from_pairs: 3 entries");
    require(m.at("a") == "1",    "from_pairs: a=1");
    require(m.at("c") == "3",    "from_pairs: c=3");

    auto empty = Arr::from_pairs(std::vector<std::pair<std::string,std::string>>{});
    require(empty.empty(), "from_pairs: empty → empty map");
}

static void test_shuffle() {
    std::cout << "--- Arr::shuffle ---\n";
    std::vector<int> v{1,2,3,4,5,6,7,8,9,10};
    auto s = Arr::shuffle(v);
    require(s.size() == v.size(), "shuffle: same size");
    // Check same elements (sort both and compare)
    auto sv = s, vv = v;
    std::sort(sv.begin(), sv.end());
    std::sort(vv.begin(), vv.end());
    require(sv == vv, "shuffle: same elements");
}

static void test_cross_join() {
    std::cout << "--- Arr::cross_join ---\n";
    std::vector<std::vector<std::string>> arrs{{"a","b"}, {"1","2"}};
    auto result = Arr::cross_join(arrs);
    require(result.size() == 4, "cross_join: 2x2 = 4");
    // Check a few combinations
    bool found_a1 = false, found_b2 = false;
    for (const auto &combo : result) {
        if (combo.size() == 2 && combo[0] == "a" && combo[1] == "1") found_a1 = true;
        if (combo.size() == 2 && combo[0] == "b" && combo[1] == "2") found_b2 = true;
    }
    require(found_a1, "cross_join: contains [a,1]");
    require(found_b2, "cross_join: contains [b,2]");

    // Single array → identity
    std::vector<std::vector<std::string>> single{{"x","y","z"}};
    auto s = Arr::cross_join(single);
    require(s.size() == 3, "cross_join: single array → 3 single-element combos");
}

int main() {
    test_get_has_set_forget();
    test_only_except();
    test_flatten();
    test_first_last();
    test_wrap();
    test_pluck();
    test_where();
    test_sort_by();
    test_unique();
    test_chunk();
    test_uuid4();
    test_is_uuid();
    test_dot_undot();
    test_from_pairs();
    test_shuffle();
    test_cross_join();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
