// include/caramel/broadcasting/broadcast.hpp
// Laravel-compatible broadcasting: channels, authorization, event dispatch and fakes
//
// Features:
//   - Channel types: BroadcastChannel, PrivateChannel, PresenceChannel
//   - ShouldBroadcast concept: broadcastOn()/broadcastAs()/broadcastWith()
//   - Channel authorization callbacks (Broadcast::channel())
//   - BroadcastManager: null/log/fake drivers
//   - BroadcastEvent record for inspection
//   - FakeBroadcast: assertion helpers (assert_on/assert_nothing)
//   - Broadcast static facade
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// Channel types
// ---------------------------------------------------------------------------
enum class ChannelType { PUBLIC, PRIVATE, PRESENCE };

struct BroadcastChannel {
    std::string name;
    ChannelType type{ChannelType::PUBLIC};

    explicit BroadcastChannel(std::string n, ChannelType t = ChannelType::PUBLIC)
        : name(std::move(n)), type(t) {}

    bool is_private()   const { return type == ChannelType::PRIVATE; }
    bool is_presence()  const { return type == ChannelType::PRESENCE; }
    bool is_public()    const { return type == ChannelType::PUBLIC; }
};

// Convenience factory functions matching Laravel naming
inline BroadcastChannel Channel(std::string name) {
    return BroadcastChannel{std::move(name), ChannelType::PUBLIC};
}
inline BroadcastChannel PrivateChannel(std::string name) {
    return BroadcastChannel{std::move(name), ChannelType::PRIVATE};
}
inline BroadcastChannel PresenceChannel(std::string name) {
    return BroadcastChannel{std::move(name), ChannelType::PRESENCE};
}

// ---------------------------------------------------------------------------
// BroadcastEvent — record of a dispatched broadcast
// ---------------------------------------------------------------------------
struct BroadcastEvent {
    std::string              event_class;  // typeid name
    std::string              event_name;   // broadcastAs() value
    std::vector<BroadcastChannel> channels;
    std::unordered_map<std::string,std::string> payload; // broadcastWith()
};

// ---------------------------------------------------------------------------
// ShouldBroadcast concept — events implement these methods
// ---------------------------------------------------------------------------
template<typename T>
concept BroadcastableEvent = requires(const T &e) {
    { e.broadcast_on() }   -> std::convertible_to<std::vector<BroadcastChannel>>;
    { e.broadcast_as() }   -> std::convertible_to<std::string>;
    { e.broadcast_with() } -> std::convertible_to<std::unordered_map<std::string,std::string>>;
};

// ---------------------------------------------------------------------------
// BroadcastDriver interface
// ---------------------------------------------------------------------------
class BroadcastDriver {
public:
    virtual ~BroadcastDriver() = default;
    virtual void broadcast(const BroadcastEvent &event) = 0;
};

// ---------------------------------------------------------------------------
// NullBroadcastDriver — discards events
// ---------------------------------------------------------------------------
class NullBroadcastDriver : public BroadcastDriver {
public:
    void broadcast(const BroadcastEvent &) override {}
};

// ---------------------------------------------------------------------------
// LogBroadcastDriver — logs a summary
// ---------------------------------------------------------------------------
class LogBroadcastDriver : public BroadcastDriver {
public:
    using Sink = std::function<void(const std::string &)>;
    explicit LogBroadcastDriver(Sink sink) : sink_(std::move(sink)) {}

    void broadcast(const BroadcastEvent &ev) override {
        std::string msg = "[Broadcast] " + ev.event_name + " on ";
        for (auto &ch : ev.channels) msg += ch.name + " ";
        sink_(msg);
    }

private:
    Sink sink_;
};

// ---------------------------------------------------------------------------
// Channel authorization
// ---------------------------------------------------------------------------
using ChannelAuthCallback = std::function<bool(const std::string &channel_name,
                                               const std::string &user_id)>;

// ---------------------------------------------------------------------------
// BroadcastManager
// ---------------------------------------------------------------------------
class BroadcastManager {
public:
    explicit BroadcastManager(std::unique_ptr<BroadcastDriver> driver = nullptr)
        : driver_(std::move(driver)) {
        if (!driver_) driver_ = std::make_unique<NullBroadcastDriver>();
    }

    void set_driver(std::unique_ptr<BroadcastDriver> d) { driver_ = std::move(d); }

    // Register a channel authorization callback
    // channel_pattern may contain {param} placeholders
    void channel(const std::string &channel_pattern, ChannelAuthCallback cb) {
        auth_callbacks_[channel_pattern] = std::move(cb);
    }

    // Check if user is authorized for a private/presence channel
    bool authorize(const std::string &channel_name, const std::string &user_id) const {
        // Exact match first
        auto it = auth_callbacks_.find(channel_name);
        if (it != auth_callbacks_.end())
            return it->second(channel_name, user_id);

        // Pattern match: "orders.{id}" matches "orders.42"
        for (auto &[pattern, cb] : auth_callbacks_) {
            if (matches_pattern(pattern, channel_name))
                return cb(channel_name, user_id);
        }
        return false; // deny by default
    }

    // Dispatch a broadcastable event
    template<BroadcastableEvent E>
    void event(const E &e) {
        BroadcastEvent rec;
        rec.event_class = typeid(e).name();
        rec.event_name  = e.broadcast_as();
        rec.channels    = e.broadcast_on();
        rec.payload     = e.broadcast_with();
        driver_->broadcast(rec);
    }

    // Raw dispatch with explicit data
    void raw(const std::string &channel_name, const std::string &event_name,
             const std::unordered_map<std::string,std::string> &payload = {}) {
        BroadcastEvent rec;
        rec.event_name = event_name;
        rec.channels   = {BroadcastChannel{channel_name}};
        rec.payload    = payload;
        driver_->broadcast(rec);
    }

private:
    std::unique_ptr<BroadcastDriver>                       driver_;
    std::unordered_map<std::string, ChannelAuthCallback>   auth_callbacks_;

    // Simple pattern matching: "orders.{id}" matches "orders.42"
    static bool matches_pattern(const std::string &pattern,
                                const std::string &channel) {
        // Find '{' in pattern
        auto lbrace = pattern.find('{');
        if (lbrace == std::string::npos) return false; // no wildcard
        // Prefix before the first placeholder must match
        if (channel.substr(0, lbrace) != pattern.substr(0, lbrace)) return false;
        // After matching prefix: ignore rest (simple single-segment wildcard)
        return true;
    }
};

// ---------------------------------------------------------------------------
// FakeBroadcast — test double; records dispatched events
// ---------------------------------------------------------------------------
class FakeBroadcast {
public:
    // Satisfy BroadcastDriver-like interface for direct use
    template<BroadcastableEvent E>
    void event(const E &e) {
        BroadcastEvent rec;
        rec.event_class = typeid(e).name();
        rec.event_name  = e.broadcast_as();
        rec.channels    = e.broadcast_on();
        rec.payload     = e.broadcast_with();
        events_.push_back(std::move(rec));
    }

    void raw(const std::string &channel_name, const std::string &event_name,
             const std::unordered_map<std::string,std::string> &payload = {}) {
        BroadcastEvent rec;
        rec.event_name = event_name;
        rec.channels   = {BroadcastChannel{channel_name}};
        rec.payload    = payload;
        events_.push_back(std::move(rec));
    }

    // Assertions
    void assert_on(const std::string &channel_name) const {
        for (auto &ev : events_)
            for (auto &ch : ev.channels)
                if (ch.name == channel_name) return;
        throw std::logic_error("FakeBroadcast: nothing broadcast on " + channel_name);
    }

    void assert_event(const std::string &event_name_substr) const {
        for (auto &ev : events_)
            if (ev.event_name.find(event_name_substr) != std::string::npos) return;
        throw std::logic_error("FakeBroadcast: event not found: " + event_name_substr);
    }

    void assert_nothing_broadcast() const {
        if (!events_.empty())
            throw std::logic_error("FakeBroadcast: expected nothing, got " +
                                   std::to_string(events_.size()));
    }

    bool was_broadcast_on(const std::string &channel_name) const {
        for (auto &ev : events_)
            for (auto &ch : ev.channels)
                if (ch.name == channel_name) return true;
        return false;
    }

    std::size_t broadcast_count() const { return events_.size(); }
    const std::vector<BroadcastEvent> &events() const { return events_; }

    void push(const BroadcastEvent &ev) { events_.push_back(ev); }

    void reset() { events_.clear(); }

private:
    std::vector<BroadcastEvent> events_;
};

// ---------------------------------------------------------------------------
// FakeBroadcastDriver — wraps FakeBroadcast as a driver
// ---------------------------------------------------------------------------
class FakeBroadcastDriver : public BroadcastDriver {
public:
    FakeBroadcast fake;
    void broadcast(const BroadcastEvent &ev) override { fake.push(ev); }
};

// ---------------------------------------------------------------------------
// Broadcast static facade
// ---------------------------------------------------------------------------
class Broadcast {
public:
    static BroadcastManager &manager() {
        static BroadcastManager instance;
        return instance;
    }

    static void channel(const std::string &pattern, ChannelAuthCallback cb) {
        manager().channel(pattern, std::move(cb));
    }

    static bool authorize(const std::string &channel, const std::string &user_id) {
        return manager().authorize(channel, user_id);
    }

    template<BroadcastableEvent E>
    static void event(const E &e) { manager().event(e); }

    static void raw(const std::string &ch, const std::string &ev,
                    const std::unordered_map<std::string,std::string> &payload = {}) {
        manager().raw(ch, ev, payload);
    }
};

} // namespace caramel
