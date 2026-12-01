#pragma once
// caramel/bus/batch.hpp
// Laravel Bus chains and batches for composable job pipelines.
//
// **JobChain** — a sequence of jobs executed one after another.
//   If any job throws, the chain is aborted and the catch_callback is invoked.
//
// **JobBatch** — a group of jobs dispatched together; tracks completion.
//   - then(fn)   — called when all jobs succeed
//   - catch(fn)  — called if any job fails
//   - finally(fn)— called in all cases after the batch completes
//
// Usage:
//   // Chain (sequential):
//   JobChain chain;
//   chain.add(ProcessPayment{order})
//        .add(SendConfirmationEmail{order})
//        .add(UpdateInventory{order})
//        .dispatch();  // runs synchronously; throws on failure
//
//   // Batch (parallel, tracked):
//   auto batch = PendingBatch{}
//       .add(ImportRow{1})
//       .add(ImportRow{2})
//       .then([](const JobBatch &b){ std::cout << "done: " << b.total_jobs() << "\n"; })
//       .catch_([](const JobBatch &b){ std::cerr << "failed!\n"; })
//       .dispatch();

#include <caramel/bus/dispatcher.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// JobChain — sequential execution with catch/finally callbacks
// ---------------------------------------------------------------------------
class JobChain {
public:
    using CatchCallback   = std::function<void(std::exception_ptr)>;
    using FinallyCallback = std::function<void()>;

    JobChain() = default;

    // Add any callable job (lambda, functor, or struct with handle())
    JobChain &then(std::function<void()> job) {
        jobs_.push_back(std::move(job));
        return *this;
    }

    // Add a job struct that has a handle() method
    template <typename Job>
        requires requires(Job j) { j.handle(); }
    JobChain &add(Job &&job) {
        return then([j = std::forward<Job>(job)]() mutable { j.handle(); });
    }

    // Set the catch callback (called if a job throws)
    JobChain &catch_(CatchCallback cb) {
        catch_cb_ = std::move(cb);
        return *this;
    }

    // Set the finally callback (always called after the chain)
    JobChain &finally(FinallyCallback cb) {
        finally_cb_ = std::move(cb);
        return *this;
    }

    // Execute all jobs in sequence; aborts on first failure
    // Returns false if the chain was aborted, true if all succeeded.
    bool dispatch() {
        bool ok = true;
        try {
            for (auto &job : jobs_)
                job();
        } catch (...) {
            ok = false;
            if (catch_cb_)
                catch_cb_(std::current_exception());
        }
        if (finally_cb_)
            finally_cb_();
        return ok;
    }

    int64_t job_count() const { return static_cast<int64_t>(jobs_.size()); }

private:
    std::vector<std::function<void()>> jobs_;
    CatchCallback   catch_cb_;
    FinallyCallback finally_cb_;
};

// ---------------------------------------------------------------------------
// JobBatch — parallel execution with completion tracking
// ---------------------------------------------------------------------------
class JobBatch;

struct BatchState {
    int64_t total      = 0;
    std::atomic<int64_t> pending  {0};
    std::atomic<int64_t> processed{0};
    std::atomic<int64_t> failed_count{0};
    bool cancelled = false;
    std::string id;

    std::function<void(const JobBatch &)> then_cb;
    std::function<void(const JobBatch &)> catch_cb;
    std::function<void(const JobBatch &)> finally_cb;
};

class JobBatch {
public:
    explicit JobBatch(std::shared_ptr<BatchState> state)
        : state_(std::move(state)) {}

    int64_t total_jobs()      const { return state_->total; }
    int64_t pending_jobs()    const { return state_->pending.load(); }
    int64_t processed_jobs()  const { return state_->processed.load(); }
    int64_t failed_jobs()     const { return state_->failed_count.load(); }
    bool    has_failures()    const { return state_->failed_count.load() > 0; }
    bool    is_cancelled()    const { return state_->cancelled; }
    bool    finished()        const { return state_->pending.load() == 0; }
    const std::string &id()   const { return state_->id; }

    double progress() const {
        if (state_->total == 0) return 1.0;
        return static_cast<double>(state_->processed.load()) /
               static_cast<double>(state_->total);
    }

private:
    std::shared_ptr<BatchState> state_;
};

// ---------------------------------------------------------------------------
// PendingBatch — builder for a JobBatch
// ---------------------------------------------------------------------------
class PendingBatch {
public:
    PendingBatch() = default;

    PendingBatch &add(std::function<void()> job) {
        jobs_.push_back(std::move(job));
        return *this;
    }

    // Add any job struct that has a handle() method (not a lambda/function)
    template <typename Job>
        requires requires(Job j) { j.handle(); }
    PendingBatch &add(Job &&job) {
        return add([j = std::forward<Job>(job)]() mutable { j.handle(); });
    }

    PendingBatch &then(std::function<void(const JobBatch &)> cb) {
        then_cb_ = std::move(cb);
        return *this;
    }

    PendingBatch &catch_(std::function<void(const JobBatch &)> cb) {
        catch_cb_ = std::move(cb);
        return *this;
    }

    PendingBatch &finally(std::function<void(const JobBatch &)> cb) {
        finally_cb_ = std::move(cb);
        return *this;
    }

    // Dispatch the batch synchronously (runs all jobs, then fires callbacks).
    // Returns the completed JobBatch for inspection.
    JobBatch dispatch() {
        auto state = std::make_shared<BatchState>();
        state->total   = static_cast<int64_t>(jobs_.size());
        state->pending = state->total;
        state->then_cb   = std::move(then_cb_);
        state->catch_cb  = std::move(catch_cb_);
        state->finally_cb = std::move(finally_cb_);
        // Generate a simple ID
        state->id = "batch-" + std::to_string(
            std::chrono::system_clock::now().time_since_epoch().count());

        JobBatch batch{state};

        bool any_failed = false;
        for (auto &job : jobs_) {
            try {
                job();
            } catch (...) {
                ++state->failed_count;
                any_failed = true;
            }
            ++state->processed;
            --state->pending;
        }

        if (!any_failed && state->then_cb)
            state->then_cb(batch);
        if (any_failed && state->catch_cb)
            state->catch_cb(batch);
        if (state->finally_cb)
            state->finally_cb(batch);

        return batch;
    }

    int64_t job_count() const { return static_cast<int64_t>(jobs_.size()); }

private:
    std::vector<std::function<void()>> jobs_;
    std::function<void(const JobBatch &)> then_cb_;
    std::function<void(const JobBatch &)> catch_cb_;
    std::function<void(const JobBatch &)> finally_cb_;
};

// ---------------------------------------------------------------------------
// Extend Bus to support chains and batches
// ---------------------------------------------------------------------------
class BusChaining {
public:
    // Create a chain
    static JobChain chain() { return JobChain{}; }

    // Create a pending batch
    static PendingBatch batch() { return PendingBatch{}; }

    // Dispatch a chain inline
    template <typename... Jobs>
    static bool dispatch_chain(Jobs &&...jobs) {
        JobChain chain;
        (chain.add(std::forward<Jobs>(jobs)), ...);
        return chain.dispatch();
    }
};

} // namespace caramel
