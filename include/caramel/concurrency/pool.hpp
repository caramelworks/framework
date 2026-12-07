#pragma once
// caramel/concurrency/pool.hpp
// Laravel Concurrency / async task execution.
//
// Provides:
//   - ThreadPool: bounded pool of worker threads, submit tasks, wait for results
//   - Concurrency::run(tasks) — run N callables concurrently, collect results
//   - Concurrency::defer(fn) — returns std::future<T>
//   - Concurrency::map(collection, fn) — parallel map, ordered results
//
// Modelled after Laravel's Concurrency facade (Laravel 11+) which runs tasks
// in parallel worker processes/fibers. Caramel uses std::thread and std::future
// for portability with no additional dependencies.
//
// Thread safety: ThreadPool is fully thread-safe. Submit from any thread.
//
// Usage:
//   auto pool = ThreadPool(4);
//   auto f1 = pool.submit([]{ return 42; });
//   auto f2 = pool.submit([]{ return 100; });
//   pool.wait();  // wait for all pending tasks
//
//   // High-level API:
//   auto results = Concurrency::run({
//       []{ return std::string("a"); },
//       []{ return std::string("b"); },
//   });
//   // results = {"a", "b"}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// ThreadPool — bounded worker thread pool
// ---------------------------------------------------------------------------
class ThreadPool {
public:
    explicit ThreadPool(std::size_t num_threads = std::thread::hardware_concurrency()) {
        if (num_threads == 0) num_threads = 1;
        for (std::size_t i = 0; i < num_threads; ++i)
            workers_.emplace_back([this]{ worker_loop(); });
    }

    ~ThreadPool() {
        shutdown();
    }

    // Non-copyable, non-movable (workers hold a pointer to this)
    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;

    // Submit a callable; returns std::future<R>
    template <typename F, typename R = std::invoke_result_t<F>>
    std::future<R> submit(F &&fn) {
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(fn));
        auto future = task->get_future();
        {
            std::lock_guard lock(mu_);
            if (stopped_)
                throw std::runtime_error("ThreadPool is stopped");
            queue_.emplace([task]{ (*task)(); });
            ++pending_;
        }
        cv_.notify_one();
        return future;
    }

    // Wait until all currently-queued tasks have completed
    void wait() {
        std::unique_lock lock(mu_);
        done_cv_.wait(lock, [this]{ return pending_ == 0; });
    }

    // Gracefully stop accepting new tasks and drain the queue
    void shutdown() {
        {
            std::lock_guard lock(mu_);
            if (stopped_) return;
            stopped_ = true;
        }
        cv_.notify_all();
        for (auto &t : workers_)
            if (t.joinable()) t.join();
    }

    std::size_t thread_count() const { return workers_.size(); }

    // Number of tasks currently queued or running
    int64_t pending_count() const {
        std::lock_guard lock(mu_);
        return pending_;
    }

private:
    void worker_loop() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock lock(mu_);
                cv_.wait(lock, [this]{ return stopped_ || !queue_.empty(); });
                if (stopped_ && queue_.empty()) return;
                task = std::move(queue_.front());
                queue_.pop();
            }
            task();
            {
                std::lock_guard lock(mu_);
                --pending_;
                if (pending_ == 0) done_cv_.notify_all();
            }
        }
    }

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable done_cv_;
    std::queue<std::function<void()>> queue_;
    std::vector<std::thread> workers_;
    int64_t pending_ = 0;
    bool stopped_ = false;
};

// ---------------------------------------------------------------------------
// Concurrency — high-level parallel execution API
// ---------------------------------------------------------------------------
class Concurrency {
public:
    // Run N tasks concurrently; return vector of results in submission order.
    // All tasks run on a temporary pool; blocks until all complete.
    template <typename F, typename R = std::invoke_result_t<F>>
    static std::vector<R> run(std::vector<F> tasks) {
        if (tasks.empty()) return {};
        ThreadPool pool(std::min(tasks.size(), std::size_t{std::thread::hardware_concurrency()}));
        std::vector<std::future<R>> futures;
        futures.reserve(tasks.size());
        for (auto &task : tasks)
            futures.push_back(pool.submit(std::move(task)));
        pool.wait();
        std::vector<R> results;
        results.reserve(futures.size());
        for (auto &f : futures)
            results.push_back(f.get());
        return results;
    }

    // Run tasks returning void concurrently; block until all done.
    static void run_void(std::vector<std::function<void()>> tasks) {
        if (tasks.empty()) return;
        ThreadPool pool(std::min(tasks.size(),
                                 std::size_t{std::thread::hardware_concurrency()}));
        std::vector<std::future<void>> futures;
        for (auto &task : tasks)
            futures.push_back(pool.submit(std::move(task)));
        pool.wait();
        for (auto &f : futures)
            f.get();  // rethrow any exceptions
    }

    // Defer a single task on a one-shot thread; returns std::future<R>
    template <typename F, typename R = std::invoke_result_t<F>>
    static std::future<R> defer(F &&fn) {
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(fn));
        auto future = task->get_future();
        std::thread([task]{ (*task)(); }).detach();
        return future;
    }

    // Parallel map: apply fn to each element of collection, return results.
    template <typename T, typename F,
              typename R = std::invoke_result_t<F, const T &>>
    static std::vector<R> map(const std::vector<T> &collection, F fn) {
        std::vector<std::function<R()>> tasks;
        tasks.reserve(collection.size());
        for (auto &item : collection)
            tasks.push_back([&item, fn]{ return fn(item); });
        return run<std::function<R()>, R>(std::move(tasks));
    }

    // parallel_each — apply fn to each element (void return), block until done
    template <typename T, typename F>
    static void each(const std::vector<T> &collection, F fn) {
        std::vector<std::function<void()>> tasks;
        for (auto &item : collection)
            tasks.push_back([&item, fn]{ fn(item); });
        run_void(std::move(tasks));
    }

    // first_completed — returns the result of whichever task finishes first
    // (remaining tasks continue but their results are discarded)
    template <typename F, typename R = std::invoke_result_t<F>>
    static R first_completed(std::vector<F> tasks) {
        if (tasks.empty()) throw std::runtime_error("No tasks provided");
        std::promise<R> winner;
        std::once_flag flag;
        std::atomic<int> remaining{static_cast<int>(tasks.size())};

        std::vector<std::thread> threads;
        for (auto &task : tasks) {
            threads.emplace_back([&winner, &flag, &remaining, fn = std::move(task)]() mutable {
                try {
                    R result = fn();
                    std::call_once(flag, [&]{ winner.set_value(std::move(result)); });
                } catch (...) {
                    if (--remaining == 0)
                        try { winner.set_exception(std::current_exception()); }
                        catch (...) {}
                }
            });
        }
        auto future = winner.get_future();
        R result = future.get();
        for (auto &t : threads) t.detach();
        return result;
    }
};

} // namespace caramel
