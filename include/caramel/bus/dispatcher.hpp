#pragma once
// caramel/bus/dispatcher.hpp
// Laravel Bus — synchronous command/job dispatcher with pipeline support.
//
// Features:
//   - Dispatch any callable job/command synchronously
//   - Pipeline middleware (before/after hooks around dispatch)
//   - Fake dispatcher for testing (records dispatched jobs, optionally replays)
//   - Bus::dispatch(job) static facade
//   - Queueable concept: jobs with queue_on()/delay() fluent API
//
// Laravel queue integration (async dispatch) is handled by queue.drivers;
// this module covers the synchronous dispatch path and bus abstraction.
//
// Usage:
//   struct SendEmail {
//       std::string to;
//       void handle() { /* send email to 'to' */ }
//   };
//
//   Bus::dispatch(SendEmail{"alice@example.com"});
//
//   // With pipeline middleware:
//   Dispatcher d;
//   d.pipe([](std::function<void()> next) {
//       std::cout << "before\n";
//       next();
//       std::cout << "after\n";
//   });
//   d.dispatch([]{ std::cout << "job\n"; });

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// Middleware type: given "next", call it inside any setup/teardown logic
// ---------------------------------------------------------------------------
using BusMiddleware = std::function<void(std::function<void()>)>;

// ---------------------------------------------------------------------------
// Dispatcher — synchronous command bus
// ---------------------------------------------------------------------------
class Dispatcher {
public:
    // Add a middleware to the pipeline (applied to every dispatch)
    Dispatcher &pipe(BusMiddleware mw) {
        pipeline_.push_back(std::move(mw));
        return *this;
    }

    // Dispatch a callable job (lambda, functor, etc.)
    void dispatch(std::function<void()> job) {
        // Build the middleware chain around the job
        std::function<void()> next = std::move(job);
        for (auto it = pipeline_.rbegin(); it != pipeline_.rend(); ++it) {
            auto &mw = *it;
            auto inner = next;
            next = [&mw, inner]{ mw(inner); };
        }
        next();
    }

    // Dispatch any object that has a handle() method
    template <typename Job>
    void dispatch_job(Job &&job) {
        dispatch([j = std::forward<Job>(job)]() mutable { j.handle(); });
    }

    // Map a job type to a handler (handler registry pattern)
    template <typename Job>
    void map(std::function<void(const Job &)> handler) {
        handlers_[std::type_index(typeid(Job))] =
            [handler](const void *raw) {
                handler(*static_cast<const Job *>(raw));
            };
    }

    // Dispatch via registered handler
    template <typename Job>
    void dispatch_via_map(const Job &job) {
        auto key = std::type_index(typeid(Job));
        auto it = handlers_.find(key);
        if (it == handlers_.end())
            throw std::runtime_error("No handler registered for job type");
        auto fn = [&it, &job]{ it->second(static_cast<const void *>(&job)); };
        dispatch(fn);
    }

    const std::vector<BusMiddleware> &pipeline() const { return pipeline_; }

private:
    std::vector<BusMiddleware> pipeline_;
    std::unordered_map<std::type_index, std::function<void(const void *)>> handlers_;
};

// ---------------------------------------------------------------------------
// DispatchRecord — information about a fake-dispatched job
// ---------------------------------------------------------------------------
struct DispatchRecord {
    std::string type_name;  // typeid name (approximate)
    std::function<void()> replay; // optionally replay the job
};

// ---------------------------------------------------------------------------
// FakeDispatcher — test double that records rather than executes
// ---------------------------------------------------------------------------
class FakeDispatcher {
public:
    // Capture a job without running it
    template <typename Job>
    void dispatch(Job &&job) {
        DispatchRecord rec;
        rec.type_name = typeid(Job).name();
        rec.replay = [j = std::forward<Job>(job)]() mutable { j.handle(); };
        records_.push_back(std::move(rec));
    }

    // Capture a plain callable without running it
    void dispatch_fn(std::function<void()> fn, const std::string &label = "") {
        DispatchRecord rec;
        rec.type_name = label.empty() ? "<lambda>" : label;
        rec.replay = std::move(fn);
        records_.push_back(std::move(rec));
    }

    // Replay all captured jobs
    void replay_all() {
        for (auto &r : records_) if (r.replay) r.replay();
    }

    int dispatched_count() const { return static_cast<int>(records_.size()); }

    bool was_dispatched(const std::string &type_name_fragment) const {
        for (auto &r : records_)
            if (r.type_name.find(type_name_fragment) != std::string::npos)
                return true;
        return false;
    }

    void assert_dispatched(const std::string &fragment) const {
        if (!was_dispatched(fragment))
            throw std::logic_error("FakeDispatcher: not dispatched: " + fragment);
    }

    void assert_not_dispatched(const std::string &fragment) const {
        if (was_dispatched(fragment))
            throw std::logic_error("FakeDispatcher: was dispatched: " + fragment);
    }

    void assert_nothing_dispatched() const {
        if (!records_.empty())
            throw std::logic_error("FakeDispatcher: expected nothing dispatched");
    }

    void reset() { records_.clear(); }

    const std::vector<DispatchRecord> &records() const { return records_; }

private:
    std::vector<DispatchRecord> records_;
};

// ---------------------------------------------------------------------------
// Bus — static facade around a singleton Dispatcher
// ---------------------------------------------------------------------------
class Bus {
public:
    static Dispatcher &dispatcher() {
        static Dispatcher d;
        return d;
    }

    // Dispatch a callable
    static void dispatch(std::function<void()> job) {
        dispatcher().dispatch(std::move(job));
    }

    // Dispatch any job with a handle() method
    template <typename Job>
    static void dispatch_job(Job &&job) {
        dispatcher().dispatch_job(std::forward<Job>(job));
    }

    // Add global middleware
    static void pipe(BusMiddleware mw) {
        dispatcher().pipe(std::move(mw));
    }
};

} // namespace caramel
