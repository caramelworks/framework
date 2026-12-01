#pragma once
// caramel/queue/queue.hpp
// Laravel-compatible job queue — sync and array drivers, job contracts.
//
// Features:
//   - QueueJob base concept: any struct/class with a handle() method
//   - SyncQueue: runs jobs immediately in the current process (default for dev)
//   - ArrayQueue: in-memory queue; jobs accumulate until processed by a worker
//   - Queue::push(job)       — enqueue (runs immediately on SyncQueue)
//   - Queue::later(delay, job) — dequeue after delay (SyncQueue ignores delay)
//   - Queue::size()          — pending job count
//   - Queue::pop()           — dequeue and return next job payload
//   - QueueWorker: processes jobs from an ArrayQueue in a loop
//   - FakeQueue: test double; records pushed jobs without running them
//
// Laravel's database, Redis and SQS drivers require external infrastructure.
// Those are tracked under queue.drivers as separate milestones.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// QueuePayload — serialised job envelope
// ---------------------------------------------------------------------------
struct QueuePayload {
    std::string queue_name;        // target queue
    std::string job_class;         // typeid name
    std::string connection;        // driver name
    int         max_tries = 1;
    int         tries_so_far = 0;
    int64_t     delay_seconds = 0; // seconds until available (0 = immediate)
    int64_t     available_at = 0;  // epoch seconds
    std::function<void()> handler; // the actual work
};

// ---------------------------------------------------------------------------
// QueueDriver interface
// ---------------------------------------------------------------------------
class QueueDriver {
public:
    virtual ~QueueDriver() = default;

    virtual void push(QueuePayload payload) = 0;
    virtual std::optional<QueuePayload> pop(const std::string &queue) = 0;
    virtual int64_t size(const std::string &queue) = 0;
    virtual void clear(const std::string &queue) = 0;
};

// ---------------------------------------------------------------------------
// SyncDriver — immediately executes every pushed job
// ---------------------------------------------------------------------------
class SyncDriver : public QueueDriver {
public:
    void push(QueuePayload payload) override {
        if (payload.handler) payload.handler();
    }

    std::optional<QueuePayload> pop(const std::string &) override {
        return std::nullopt; // sync driver doesn't buffer
    }

    int64_t size(const std::string &) override { return 0; }

    void clear(const std::string &) override {}
};

// ---------------------------------------------------------------------------
// ArrayDriver — in-memory FIFO queue per queue name
// ---------------------------------------------------------------------------
class ArrayDriver : public QueueDriver {
public:
    void push(QueuePayload payload) override {
        std::lock_guard lock(mu_);
        store_[payload.queue_name].push_back(std::move(payload));
    }

    std::optional<QueuePayload> pop(const std::string &queue) override {
        std::lock_guard lock(mu_);
        auto it = store_.find(queue);
        if (it == store_.end() || it->second.empty()) return std::nullopt;
        auto payload = std::move(it->second.front());
        it->second.pop_front();
        return payload;
    }

    int64_t size(const std::string &queue) override {
        std::lock_guard lock(mu_);
        auto it = store_.find(queue);
        if (it == store_.end()) return 0;
        return static_cast<int64_t>(it->second.size());
    }

    void clear(const std::string &queue) override {
        std::lock_guard lock(mu_);
        store_.erase(queue);
    }

    // All payloads on the given queue (for testing)
    std::vector<QueuePayload> all(const std::string &queue) {
        std::lock_guard lock(mu_);
        auto it = store_.find(queue);
        if (it == store_.end()) return {};
        return {it->second.begin(), it->second.end()};
    }

private:
    mutable std::mutex mu_;
    std::unordered_map<std::string, std::deque<QueuePayload>> store_;
};

// ---------------------------------------------------------------------------
// Queue — high-level per-connection facade wrapping a QueueDriver
// ---------------------------------------------------------------------------
class Queue {
public:
    static constexpr std::string_view DEFAULT_QUEUE = "default";

    explicit Queue(std::unique_ptr<QueueDriver> driver,
                   std::string connection = "sync")
        : driver_(std::move(driver)), connection_(std::move(connection)) {}

    static Queue sync() { return Queue{std::make_unique<SyncDriver>(), "sync"}; }
    static Queue array() { return Queue{std::make_unique<ArrayDriver>(), "array"}; }

    // Push a job struct (must have handle())
    template <typename Job>
    void push(Job &&job, const std::string &queue = std::string(DEFAULT_QUEUE)) {
        QueuePayload p;
        p.queue_name = queue;
        p.job_class  = typeid(job).name();
        p.connection = connection_;
        p.handler    = [j = std::forward<Job>(job)]() mutable { j.handle(); };
        driver_->push(std::move(p));
    }

    // Push a callable
    void push_fn(std::function<void()> fn,
                 const std::string &queue = std::string(DEFAULT_QUEUE),
                 const std::string &label = "<closure>") {
        QueuePayload p;
        p.queue_name = queue;
        p.job_class  = label;
        p.connection = connection_;
        p.handler    = std::move(fn);
        driver_->push(std::move(p));
    }

    // Push with a delay (SyncQueue ignores delay)
    template <typename Job>
    void later(int64_t delay_seconds, Job &&job,
               const std::string &queue = std::string(DEFAULT_QUEUE)) {
        QueuePayload p;
        p.queue_name     = queue;
        p.job_class      = typeid(job).name();
        p.connection     = connection_;
        p.delay_seconds  = delay_seconds;
        p.handler        = [j = std::forward<Job>(job)]() mutable { j.handle(); };
        driver_->push(std::move(p));
    }

    std::optional<QueuePayload> pop(const std::string &queue = std::string(DEFAULT_QUEUE)) {
        return driver_->pop(queue);
    }

    int64_t size(const std::string &queue = std::string(DEFAULT_QUEUE)) {
        return driver_->size(queue);
    }

    void clear(const std::string &queue = std::string(DEFAULT_QUEUE)) {
        driver_->clear(queue);
    }

    QueueDriver &driver() { return *driver_; }

private:
    std::unique_ptr<QueueDriver> driver_;
    std::string connection_;
};

// ---------------------------------------------------------------------------
// QueueWorker — drains an ArrayQueue by processing all pending jobs
// ---------------------------------------------------------------------------
struct WorkerResult {
    int64_t processed = 0;
    int64_t failed    = 0;
};

class QueueWorker {
public:
    explicit QueueWorker(Queue &queue) : queue_(queue) {}

    // Process up to `max_jobs` jobs from the queue; -1 = unlimited
    WorkerResult run(const std::string &queue_name = std::string(Queue::DEFAULT_QUEUE),
                     int64_t max_jobs = -1) {
        WorkerResult result;
        int64_t processed = 0;

        while (max_jobs < 0 || processed < max_jobs) {
            auto payload = queue_.pop(queue_name);
            if (!payload) break;
            try {
                if (payload->handler) payload->handler();
                ++result.processed;
            } catch (...) {
                ++result.failed;
                if (fail_handler_) {
                    try { fail_handler_(*payload, std::current_exception()); }
                    catch (...) {}
                }
            }
            ++processed;
        }

        return result;
    }

    // Set a callback for failed jobs
    QueueWorker &on_failure(
            std::function<void(const QueuePayload &, std::exception_ptr)> fn) {
        fail_handler_ = std::move(fn);
        return *this;
    }

private:
    Queue &queue_;
    std::function<void(const QueuePayload &, std::exception_ptr)> fail_handler_;
};

// ---------------------------------------------------------------------------
// FakeQueue — test double; records pushed jobs without executing
// ---------------------------------------------------------------------------
class FakeQueue {
public:
    // Push captures payload without running
    template <typename Job>
    void push(Job &&job, const std::string &queue = "default") {
        QueuePayload p;
        p.queue_name = queue;
        p.job_class  = typeid(job).name();
        p.handler    = [j = std::forward<Job>(job)]() mutable { j.handle(); };
        payloads_.push_back(std::move(p));
    }

    // Replay all captured jobs
    void replay_all() {
        for (auto &p : payloads_)
            if (p.handler) p.handler();
    }

    int64_t pushed_count() const { return static_cast<int64_t>(payloads_.size()); }

    bool was_pushed(const std::string &class_name_fragment) const {
        for (auto &p : payloads_)
            if (p.job_class.find(class_name_fragment) != std::string::npos)
                return true;
        return false;
    }

    void assert_pushed(const std::string &fragment) const {
        if (!was_pushed(fragment))
            throw std::logic_error("FakeQueue: not pushed: " + fragment);
    }

    void assert_not_pushed(const std::string &fragment) const {
        if (was_pushed(fragment))
            throw std::logic_error("FakeQueue: was pushed: " + fragment);
    }

    void assert_nothing_pushed() const {
        if (!payloads_.empty())
            throw std::logic_error("FakeQueue: expected nothing pushed");
    }

    void reset() { payloads_.clear(); }

    const std::vector<QueuePayload> &payloads() const { return payloads_; }

private:
    std::vector<QueuePayload> payloads_;
};

} // namespace caramel
