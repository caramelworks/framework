// tests/lazy_collection.cpp — unit tests for LazyCollection
#include <caramel/support/lazy_collection.hpp>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel;
using LC = LazyCollection<int>;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void eq_vec(const std::vector<int> &a, std::vector<int> b, const char *msg) {
    require(a == b, msg);
}

// ---------------------------------------------------------------------------

static void test_range() {
    std::cout << "--- range ---\n";
    eq_vec(LC::range(1, 6).all(), {1,2,3,4,5}, "range(1,6)");
    eq_vec(LC::range(0, 10, 2).all(), {0,2,4,6,8}, "range with step=2");
    eq_vec(LC::range_inclusive(1, 5).all(), {1,2,3,4,5}, "range_inclusive(1,5)");
}

static void test_from_vector() {
    std::cout << "--- from vector ---\n";
    eq_vec(LC::from({10,20,30}).all(), {10,20,30}, "from vector");
    eq_vec(LC::of({1,2,3}).all(), {1,2,3}, "from initializer_list");
}

static void test_filter() {
    std::cout << "--- filter ---\n";
    auto evens = LC::range(1, 11).filter([](int n){ return n % 2 == 0; }).all();
    eq_vec(evens, {2,4,6,8,10}, "filter evens");
}

static void test_map() {
    std::cout << "--- map ---\n";
    auto squares = LC::range(1, 6).map<int>([](const int &n){ return n*n; }).all();
    eq_vec(squares, {1,4,9,16,25}, "map squares");
}

static void test_take() {
    std::cout << "--- take ---\n";
    eq_vec(LC::range(0, 100).take(5).all(), {0,1,2,3,4}, "take 5");
    eq_vec(LC::range(0, 3).take(10).all(), {0,1,2}, "take more than available");
}

static void test_skip() {
    std::cout << "--- skip ---\n";
    eq_vec(LC::range(1, 6).skip(2).all(), {3,4,5}, "skip 2");
    eq_vec(LC::range(1, 4).skip(10).all(), {}, "skip more than available");
}

static void test_take_while() {
    std::cout << "--- take_while ---\n";
    auto r = LC::range(1, 100).take_while([](int n){ return n < 5; }).all();
    eq_vec(r, {1,2,3,4}, "take_while < 5");
}

static void test_skip_while() {
    std::cout << "--- skip_while ---\n";
    auto r = LC::range(1, 8).skip_while([](int n){ return n < 4; }).all();
    eq_vec(r, {4,5,6,7}, "skip_while < 4");
}

static void test_chain_filter_take() {
    std::cout << "--- chain: infinite range → filter → take ---\n";
    // First 5 even squares from natural numbers
    int n = 0;
    auto gen = LazyCollection<int>::from_generator([n]() mutable -> std::optional<int> {
        return n++;
    });
    auto result = gen.map<int>([](const int &x){ return x*x; })
                     .filter([](const int &x){ return x % 2 == 0; })
                     .take(5)
                     .all();
    eq_vec(result, {0,4,16,36,64}, "infinite chain: first 5 even squares");
}

static void test_first_last() {
    std::cout << "--- first / last ---\n";
    auto lc = LC::range(1, 6);
    auto f = lc.first();
    require(f.has_value() && *f == 1, "first is 1");
    auto l = lc.last();
    require(l.has_value() && *l == 5, "last is 5");

    auto fp = LC::range(1, 10).first([](int n){ return n > 5; });
    require(fp.has_value() && *fp == 6, "first with predicate is 6");
}

static void test_count() {
    std::cout << "--- count ---\n";
    require(LC::range(0, 10).count() == 10, "count of range(0,10) is 10");
    require(LC::from({}).count() == 0, "empty count is 0");
}

static void test_reduce() {
    std::cout << "--- reduce ---\n";
    int sum = LC::range(1, 6).reduce<int>(0, [](int acc, const int &v){ return acc+v; });
    require(sum == 15, "reduce sum 1..5 = 15");
}

static void test_any_all_contains() {
    std::cout << "--- any / all_match / contains ---\n";
    require(LC::range(1,6).any([](int n){ return n==3; }), "any 3 in 1..5");
    require(!LC::range(1,6).any([](int n){ return n==6; }), "not any 6 in 1..5");
    require(LC::range(1,6).all_match([](int n){ return n>0; }), "all_match > 0");
    require(!LC::range(1,6).all_match([](int n){ return n>3; }), "not all_match > 3");
    require(LC::range(1,6).contains(4), "contains 4");
    require(!LC::range(1,6).contains(6), "not contains 6");
}

static void test_unique() {
    std::cout << "--- unique ---\n";
    eq_vec(LC::of({1,2,2,3,1,4}).unique().all(), {1,2,3,4}, "unique");
}

static void test_chunk() {
    std::cout << "--- chunk ---\n";
    auto chunks = LC::range(1, 8).chunk(3).all();
    require(chunks.size() == 3,            "3 chunks from 7 items");
    eq_vec(chunks[0].to_vector(), {1,2,3}, "chunk 0");
    eq_vec(chunks[1].to_vector(), {4,5,6}, "chunk 1");
    eq_vec(chunks[2].to_vector(), {7},     "chunk 2 (partial)");
}

static void test_flat_map() {
    std::cout << "--- flat_map ---\n";
    auto r = LC::range(1,4)
               .flat_map<int>([](const int &n) -> std::vector<int> {
                   return {n, n*10};
               })
               .all();
    eq_vec(r, {1,10,2,20,3,30}, "flat_map");
}

static void test_is_empty() {
    std::cout << "--- is_empty ---\n";
    require(LC::from({}).is_empty(), "empty range is_empty");
    require(!LC::range(1,3).is_empty(), "non-empty range not is_empty");
}

static void test_collect() {
    std::cout << "--- collect to Collection ---\n";
    auto c = LC::range(1,4).collect();
    require(c.count() == 3, "collect count 3");
}

static void test_string_lazy() {
    std::cout << "--- string lazy ---\n";
    using SL = LazyCollection<std::string>;
    auto r = SL::from({"hello","world","foo","bar"})
                 .filter([](const std::string &s){ return s.size() > 3; })
                 .all();
    require(r.size() == 2,       "2 strings > 3 chars");
    require(r[0] == "hello",     "first is hello");
    require(r[1] == "world",     "second is world");
}

int main() {
    test_range();
    test_from_vector();
    test_filter();
    test_map();
    test_take();
    test_skip();
    test_take_while();
    test_skip_while();
    test_chain_filter_take();
    test_first_last();
    test_count();
    test_reduce();
    test_any_all_contains();
    test_unique();
    test_chunk();
    test_flat_map();
    test_is_empty();
    test_collect();
    test_string_lazy();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
