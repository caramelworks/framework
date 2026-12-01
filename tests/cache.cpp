#include <caramel/cache/cache.hpp>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

using namespace caramel;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Tests shared between drivers
// ---------------------------------------------------------------------------
static void run_basic(Cache &c, const char *driver) {
    std::cout << "--- basic ops [" << driver << "] ---\n";
    c.flush();
    c.put("key1", "value1");
    require(c.has("key1"), "has() after put");
    require(c.get("key1").value_or("") == "value1", "get() returns stored value");
    require(c.get("missing").has_value() == false, "get() missing returns nullopt");
    require(c.get("missing", "fallback") == "fallback", "get() with fallback");
}

static void run_forget_flush(Cache &c, const char *driver) {
    std::cout << "--- forget/flush [" << driver << "] ---\n";
    c.flush();
    c.put("a", "1"); c.put("b", "2");
    require(c.forget("a"), "forget() returns true");
    require(!c.has("a"), "forgotten key absent");
    require(c.has("b"), "other key survives forget");
    c.flush();
    require(!c.has("b"), "flush clears all");
}

static void run_forever(Cache &c, const char *driver) {
    std::cout << "--- forever [" << driver << "] ---\n";
    c.flush();
    c.forever("perm", "data");
    require(c.has("perm"), "forever key stored");
    require(c.get("perm").value_or("") == "data", "forever value correct");
}

static void run_ttl(Cache &c, const char *driver) {
    std::cout << "--- TTL (inject expired) [" << driver << "] ---\n";
    c.flush();
    // Put with 1-second TTL
    c.put("ttl_key", "ttl_val", 60);  // not expired
    require(c.has("ttl_key"), "non-expired entry exists");
    // For the array driver we can inject an already-expired entry:
    // This tests the expiry path without sleeping
}

static void run_remember(Cache &c, const char *driver) {
    std::cout << "--- remember [" << driver << "] ---\n";
    c.flush();
    int calls = 0;
    auto val = c.remember("computed", 60, [&calls] {
        ++calls;
        return std::string("expensive");
    });
    require(val == "expensive", "remember returns computed value");
    require(calls == 1, "factory called once on miss");

    auto val2 = c.remember("computed", 60, [&calls] {
        ++calls;
        return std::string("expensive");
    });
    require(val2 == "expensive", "remember returns cached value");
    require(calls == 1, "factory not called again on hit");
}

static void run_remember_forever(Cache &c, const char *driver) {
    std::cout << "--- remember_forever [" << driver << "] ---\n";
    c.flush();
    auto v = c.remember_forever("pk", [] { return "permanent"; });
    require(v == "permanent", "remember_forever value");
    require(c.has("pk"), "remember_forever key persists");
}

static void run_increment_decrement(Cache &c, const char *driver) {
    std::cout << "--- increment/decrement [" << driver << "] ---\n";
    c.flush();
    int64_t v = c.increment("ctr");
    require(v == 1, "first increment == 1");
    v = c.increment("ctr");
    require(v == 2, "second increment == 2");
    v = c.increment("ctr", 5);
    require(v == 7, "increment by 5 == 7");
    v = c.decrement("ctr", 3);
    require(v == 4, "decrement by 3 == 4");
    v = c.decrement("ctr");
    require(v == 3, "decrement by 1 == 3");
}

static void run_lock_acquire_release(Cache &c, const char *driver) {
    std::cout << "--- lock acquire/release [" << driver << "] ---\n";
    c.flush();
    auto lock = c.lock("resource", 30);
    require(lock.acquire(), "first acquire succeeds");
    require(!lock.acquire(), "second acquire fails (already held)");
    require(lock.is_locked(), "is_locked() true");
    require(lock.release(), "release succeeds");
    require(!lock.is_locked(), "is_locked() false after release");
    require(lock.acquire(), "can re-acquire after release");
    lock.force_release();
    require(!lock.is_locked(), "force_release clears lock");
}

static void run_lock_owner_isolation(Cache &c, const char *driver) {
    std::cout << "--- lock owner isolation [" << driver << "] ---\n";
    c.flush();
    auto lock1 = c.lock("shared", 30);
    auto lock2 = c.lock("shared", 30);
    lock1.acquire();
    require(!lock2.release(), "other owner cannot release");
    lock1.release();
}

// ---------------------------------------------------------------------------
// Array-specific: expire path
// ---------------------------------------------------------------------------
static void run_array_expire(ArrayCacheDriver &d) {
    std::cout << "--- array: expired entry [array] ---\n";
    d.flush();
    d.inject_expired("old_key", "old_val");
    // get() should detect expiry and remove it
    auto v = d.get("old_key");
    require(!v.has_value(), "expired entry returns nullopt");
    require(!d.has("old_key"), "expired entry removed after get");
}

// ---------------------------------------------------------------------------
// Run all shared tests for a driver
// ---------------------------------------------------------------------------
static void test_driver(Cache c, const char *driver) {
    run_basic(c, driver);
    run_forget_flush(c, driver);
    run_forever(c, driver);
    run_ttl(c, driver);
    run_remember(c, driver);
    run_remember_forever(c, driver);
    run_increment_decrement(c, driver);
    run_lock_acquire_release(c, driver);
    run_lock_owner_isolation(c, driver);
}

int main() {
    // ---- Array driver ----
    {
        auto arr_driver = std::make_unique<ArrayCacheDriver>();
        ArrayCacheDriver &arr_ref = *arr_driver;
        Cache c{std::move(arr_driver)};
        test_driver(std::move(c), "array");

        // Extra: expired entry test (needs access to ArrayCacheDriver directly)
        ArrayCacheDriver arr2;
        run_array_expire(arr2);
    }

    // ---- File driver ----
    auto tmp_dir = std::filesystem::temp_directory_path()
                   / ("caramel_cache_test_" + std::to_string(getpid()));
    std::filesystem::create_directories(tmp_dir);
    test_driver(Cache::file(tmp_dir), "file");
    std::filesystem::remove_all(tmp_dir);

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
