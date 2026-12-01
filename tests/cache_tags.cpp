// tests/cache_tags.cpp — unit tests for tagged cache
#include <caramel/cache/tagged_cache.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------

static void test_basic_put_get() {
    std::cout << "--- TaggedCache put/get ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"users"});

    require(tc.put("user:1", "Alice"), "put returns true");
    auto v = tc.get("user:1");
    require(v.has_value() && *v == "Alice", "get returns value");
    require(tc.has("user:1"), "has returns true");
}

static void test_forget() {
    std::cout << "--- TaggedCache forget ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"users"});
    tc.put("user:1", "Alice");
    tc.forget("user:1");
    require(!tc.has("user:1"), "forget removes key");
}

static void test_flush_invalidates_keys() {
    std::cout << "--- TaggedCache flush invalidates namespace ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"posts"});
    tc.put("post:1", "Hello");
    tc.put("post:2", "World");
    require(tc.has("post:1"), "post:1 exists before flush");

    tc.flush();

    require(!tc.has("post:1"), "post:1 gone after flush");
    require(!tc.has("post:2"), "post:2 gone after flush");
}

static void test_flush_does_not_affect_other_tags() {
    std::cout << "--- flush doesn't affect different tags ---\n";
    auto cache = Cache::array();
    auto posts = make_tagged_cache(cache, {"posts"});
    auto users = make_tagged_cache(cache, {"users"});

    posts.put("post:1", "Hello");
    users.put("user:1", "Alice");

    posts.flush();

    require(!posts.has("post:1"), "posts flushed");
    require(users.has("user:1"), "users unaffected by posts flush");
}

static void test_multiple_tags() {
    std::cout << "--- Multiple tags on one entry ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"posts", "published"});
    tc.put("post:1", "content");
    require(tc.has("post:1"), "entry exists under both tags");

    tc.flush();
    require(!tc.has("post:1"), "entry gone after multi-tag flush");
}

static void test_remember() {
    std::cout << "--- TaggedCache remember ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"users"});
    int compute_count = 0;
    auto val = tc.remember("user:1", 60, [&]{
        ++compute_count;
        return std::string("computed");
    });
    require(val == "computed",   "remember returns computed value");
    require(compute_count == 1, "computed once");

    // Second call should not recompute
    auto val2 = tc.remember("user:1", 60, [&]{
        ++compute_count;
        return std::string("re-computed");
    });
    require(val2 == "computed",  "remember returns cached value");
    require(compute_count == 1, "not recomputed");
}

static void test_forever() {
    std::cout << "--- TaggedCache forever ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"config"});
    tc.forever("key", "persistent");
    require(tc.get("key") == "persistent", "forever value retrievable");
}

static void test_fallback() {
    std::cout << "--- TaggedCache get with fallback ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"misc"});
    require(tc.get("missing", "default") == "default", "fallback returned");
}

static void test_flush_then_re_put() {
    std::cout << "--- flush then re-put ---\n";
    auto cache = Cache::array();
    auto tc = make_tagged_cache(cache, {"items"});
    tc.put("item:1", "v1");
    tc.flush();
    tc.put("item:1", "v2");
    require(tc.get("item:1") == "v2", "re-put after flush works");
}

static void test_independent_tag_instances() {
    std::cout << "--- Independent tag instances share driver ---\n";
    auto cache = Cache::array();
    auto tc1 = make_tagged_cache(cache, {"shared"});
    auto tc2 = make_tagged_cache(cache, {"shared"});

    tc1.put("key", "from-tc1");
    require(tc2.get("key") == "from-tc1", "tc2 reads tc1's value (same namespace)");

    tc1.flush();
    require(!tc2.has("key"), "tc2 also invalidated by tc1 flush");
}

int main() {
    test_basic_put_get();
    test_forget();
    test_flush_invalidates_keys();
    test_flush_does_not_affect_other_tags();
    test_multiple_tags();
    test_remember();
    test_forever();
    test_fallback();
    test_flush_then_re_put();
    test_independent_tag_instances();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
