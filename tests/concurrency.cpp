// tests/concurrency.cpp — unit tests for ThreadPool and Concurrency
#include <caramel/concurrency/pool.hpp>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------

static void test_thread_pool_basic() {
    std::cout << "--- ThreadPool basic submit ---\n";
    ThreadPool pool(2);
    auto f1 = pool.submit([]{ return 42; });
    auto f2 = pool.submit([]{ return 100; });
    pool.wait();
    require(f1.get() == 42,  "f1 result is 42");
    require(f2.get() == 100, "f2 result is 100");
}

static void test_thread_pool_many_tasks() {
    std::cout << "--- ThreadPool many tasks ---\n";
    ThreadPool pool(4);
    std::atomic<int> counter{0};
    std::vector<std::future<void>> futures;
    for (int i = 0; i < 100; ++i)
        futures.push_back(pool.submit([&counter]{ ++counter; }));
    pool.wait();
    require(counter == 100, "all 100 tasks ran");
}

static void test_thread_pool_ordering() {
    std::cout << "--- ThreadPool result ordering ---\n";
    ThreadPool pool(3);
    std::vector<std::future<int>> futures;
    for (int i = 0; i < 10; ++i)
        futures.push_back(pool.submit([i]{ return i * i; }));
    pool.wait();
    bool ok = true;
    for (int i = 0; i < 10; ++i)
        if (futures[i].get() != i * i) ok = false;
    require(ok, "each future returns its own squared value");
}

static void test_concurrency_run() {
    std::cout << "--- Concurrency::run ---\n";
    using F = std::function<int()>;
    std::vector<F> tasks = {
        []{ return 1; },
        []{ return 2; },
        []{ return 3; },
    };
    auto results = Concurrency::run<F, int>(std::move(tasks));
    require(results.size() == 3, "3 results");
    require(results[0] == 1 && results[1] == 2 && results[2] == 3, "results in order");
}

static void test_concurrency_run_void() {
    std::cout << "--- Concurrency::run_void ---\n";
    std::atomic<int> counter{0};
    std::vector<std::function<void()>> tasks;
    for (int i = 0; i < 20; ++i)
        tasks.push_back([&counter]{ ++counter; });
    Concurrency::run_void(std::move(tasks));
    require(counter == 20, "all void tasks ran");
}

static void test_concurrency_defer() {
    std::cout << "--- Concurrency::defer ---\n";
    auto f = Concurrency::defer([]{ return std::string("deferred"); });
    require(f.get() == "deferred", "deferred result correct");
}

static void test_concurrency_map() {
    std::cout << "--- Concurrency::map ---\n";
    std::vector<int> nums = {1, 2, 3, 4, 5};
    auto squares = Concurrency::map<int>(nums, [](const int &n){ return n * n; });
    require(squares.size() == 5, "5 results from map");
    bool ok = true;
    for (int i = 0; i < 5; ++i)
        if (squares[i] != (i+1)*(i+1)) ok = false;
    require(ok, "map squares correct");
}

static void test_concurrency_each() {
    std::cout << "--- Concurrency::each ---\n";
    std::vector<int> nums = {1, 2, 3};
    std::mutex mu;
    std::vector<int> results;
    Concurrency::each<int>(nums, [&mu, &results](const int &n){
        std::lock_guard lock(mu);
        results.push_back(n * 2);
    });
    require(results.size() == 3, "each called 3 times");
    // Sort since order is non-deterministic
    std::sort(results.begin(), results.end());
    require(results[0]==2 && results[1]==4 && results[2]==6, "each produces 2,4,6");
}

static void test_pool_exception_propagation() {
    std::cout << "--- ThreadPool exception propagation ---\n";
    ThreadPool pool(2);
    auto f = pool.submit([]() -> int {
        throw std::runtime_error("task failed");
        return 0;
    });
    pool.wait();
    bool threw = false;
    try { f.get(); } catch (const std::runtime_error &) { threw = true; }
    require(threw, "exception propagated via future");
}

static void test_pool_empty_tasks() {
    std::cout << "--- Concurrency::run empty ---\n";
    using F = std::function<int()>;
    auto r = Concurrency::run<F, int>({});
    require(r.empty(), "empty run returns empty");
}

static void test_pool_shutdown() {
    std::cout << "--- ThreadPool shutdown ---\n";
    {
        ThreadPool pool(2);
        for (int i = 0; i < 10; ++i)
            pool.submit([]{ /* work */ });
        pool.wait();
        // destructor calls shutdown — should not hang
    }
    require(true, "pool destroyed cleanly after wait");
}

int main() {
    test_thread_pool_basic();
    test_thread_pool_many_tasks();
    test_thread_pool_ordering();
    test_concurrency_run();
    test_concurrency_run_void();
    test_concurrency_defer();
    test_concurrency_map();
    test_concurrency_each();
    test_pool_exception_propagation();
    test_pool_empty_tasks();
    test_pool_shutdown();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
