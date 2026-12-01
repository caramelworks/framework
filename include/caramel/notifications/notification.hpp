// include/caramel/notifications/notification.hpp
// Notification channels, routing, dispatch, and fakes
#pragma once
#include <algorithm>
#include <any>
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
// Notifiable concept: any type that provides notification_routes()
// ---------------------------------------------------------------------------
class NotificationMessage;

// Forward declarations
struct MailMessage;
struct DatabaseMessage;
struct BroadcastMessage;
struct SlackMessage;

// ---------------------------------------------------------------------------
// Channel message types
// ---------------------------------------------------------------------------

struct MailMessage {
    std::string to;
    std::string subject;
    std::string body;
    std::string from;
    std::vector<std::pair<std::string,std::string>> lines; // {heading, content}

    MailMessage &subject_(std::string s) { subject = std::move(s); return *this; }
    MailMessage &from_(std::string f) { from = std::move(f); return *this; }
    MailMessage &line(std::string l) { lines.push_back({"", std::move(l)}); return *this; }
    MailMessage &greeting(std::string g) { lines.insert(lines.begin(), {"greeting", std::move(g)}); return *this; }
};

struct DatabaseMessage {
    std::string type;
    std::unordered_map<std::string,std::string> data;

    DatabaseMessage &type_(std::string t) { type = std::move(t); return *this; }
    DatabaseMessage &with(std::string k, std::string v) { data[k] = v; return *this; }
};

struct BroadcastMessage {
    std::string event_name;
    std::unordered_map<std::string,std::string> payload;
    std::vector<std::string> channels;

    BroadcastMessage &on(std::string ch) { channels.push_back(std::move(ch)); return *this; }
    BroadcastMessage &with(std::string k, std::string v) { payload[k] = v; return *this; }
};

struct SlackMessage {
    std::string text;
    std::string channel;
    std::string icon;

    SlackMessage &content(std::string t) { text = std::move(t); return *this; }
    SlackMessage &to(std::string ch) { channel = std::move(ch); return *this; }
};

// ---------------------------------------------------------------------------
// Channel enums / names
// ---------------------------------------------------------------------------
struct Channel {
    static constexpr const char *MAIL      = "mail";
    static constexpr const char *DATABASE  = "database";
    static constexpr const char *BROADCAST = "broadcast";
    static constexpr const char *SLACK     = "slack";
};

// ---------------------------------------------------------------------------
// Sent notification record (for database / fake)
// ---------------------------------------------------------------------------
struct SentNotification {
    std::string notifiable_id;
    std::string notifiable_type;
    std::string notification_type;  // typeid name
    std::string channel;
    std::unordered_map<std::string,std::string> data;
    bool read{false};
};

// ---------------------------------------------------------------------------
// Channel sinks (how channels actually deliver)
// ---------------------------------------------------------------------------
using MailSink      = std::function<void(const MailMessage &)>;
using DatabaseSink  = std::function<void(SentNotification &)>;
using BroadcastSink = std::function<void(const BroadcastMessage &)>;
using SlackSink     = std::function<void(const SlackMessage &)>;

// ---------------------------------------------------------------------------
// Notifiable interface / mixin
// ---------------------------------------------------------------------------
class Notifiable {
public:
    virtual ~Notifiable() = default;
    virtual std::string notifiable_id()   const { return ""; }
    virtual std::string notifiable_type() const { return "Notifiable"; }
    // Return preferred channel routes per channel name
    virtual std::string route_notification_for(const std::string &channel) const {
        (void)channel; return "";
    }
};

// ---------------------------------------------------------------------------
// Abstract Notification
// ---------------------------------------------------------------------------
class Notification {
public:
    virtual ~Notification() = default;

    // Which channels to send on
    virtual std::vector<std::string> via(const Notifiable &notifiable) const {
        (void)notifiable; return {Channel::MAIL};
    }

    // Per-channel message factories (override what you need)
    virtual MailMessage      to_mail(const Notifiable &)      const { return {}; }
    virtual DatabaseMessage  to_database(const Notifiable &)  const { return {}; }
    virtual BroadcastMessage to_broadcast(const Notifiable &) const { return {}; }
    virtual SlackMessage     to_slack(const Notifiable &)     const { return {}; }

    // Serialise to data map (for database/broadcast)
    virtual std::unordered_map<std::string,std::string> to_array(const Notifiable &) const { return {}; }

    std::string id; // optional UUID for tracking
};

// ---------------------------------------------------------------------------
// QueuedNotification — a pending notification envelope
// ---------------------------------------------------------------------------
struct QueuedNotification {
    std::string notifiable_id;
    std::string notifiable_type;
    std::string notification_type; // typeid name
    std::vector<std::string> channels;
    int64_t delay_seconds{0};
};

// ---------------------------------------------------------------------------
// NotificationSender — the dispatcher (sync + queued)
// ---------------------------------------------------------------------------
class NotificationSender {
public:
    NotificationSender() = default;

    void set_mail_sink(MailSink s)           { mail_sink_      = std::move(s); }
    void set_database_sink(DatabaseSink s)   { db_sink_        = std::move(s); }
    void set_broadcast_sink(BroadcastSink s) { broadcast_sink_ = std::move(s); }
    void set_slack_sink(SlackSink s)         { slack_sink_     = std::move(s); }

    // Send a notification synchronously
    void send(const Notifiable &notifiable, const Notification &notification) {
        for (auto &ch : notification.via(notifiable)) {
            dispatch(ch, notifiable, notification);
        }
    }

    // Send notification to multiple notifiables
    void send_to_many(const std::vector<const Notifiable *> &notifiables,
                      const Notification &notification) {
        for (auto *n : notifiables)
            send(*n, notification);
    }

    // Queue a notification for later processing
    void queue(const Notifiable &notifiable, const Notification &notification,
               int64_t delay_seconds = 0) {
        // Store a pending dispatch fn so we can process later
        pending_.push_back([this, ni = notifiable.notifiable_id(),
                            qt = std::string(typeid(notification).name()),
                            channels = notification.via(notifiable),
                            dispatch_fn = [this, &notifiable, &notification]() {
                                for (auto &ch : notification.via(notifiable))
                                    dispatch(ch, notifiable, notification);
                            }]() {
            dispatch_fn();
        });
        // Also record metadata for assertion
        QueuedNotification qn;
        qn.notifiable_id   = notifiable.notifiable_id();
        qn.notifiable_type = notifiable.notifiable_type();
        qn.notification_type = typeid(notification).name();
        qn.channels          = notification.via(notifiable);
        qn.delay_seconds     = delay_seconds;
        queued_meta_.push_back(std::move(qn));
    }

    void later(int64_t delay_seconds, const Notifiable &notifiable,
               const Notification &notification) {
        queue(notifiable, notification, delay_seconds);
    }

    // Process queued notifications
    std::size_t process_queue() {
        std::size_t count = pending_.size();
        for (auto &fn : pending_) fn();
        pending_.clear();
        queued_meta_.clear();
        return count;
    }

    std::size_t queued_count() const { return queued_meta_.size(); }
    const std::vector<QueuedNotification> &queued() const { return queued_meta_; }

private:
    MailSink      mail_sink_;
    DatabaseSink  db_sink_;
    BroadcastSink broadcast_sink_;
    SlackSink     slack_sink_;

    std::vector<std::function<void()>>   pending_;
    std::vector<QueuedNotification>      queued_meta_;

    void dispatch(const std::string &channel,
                  const Notifiable &notifiable,
                  const Notification &notification) {
        if (channel == Channel::MAIL && mail_sink_) {
            auto msg = notification.to_mail(notifiable);
            msg.to = notifiable.route_notification_for(Channel::MAIL);
            mail_sink_(msg);
        } else if (channel == Channel::DATABASE) {
            SentNotification rec;
            rec.notifiable_id   = notifiable.notifiable_id();
            rec.notifiable_type = notifiable.notifiable_type();
            rec.notification_type = typeid(notification).name();
            rec.channel = Channel::DATABASE;
            rec.data    = notification.to_array(notifiable);
            if (db_sink_) db_sink_(rec);
        } else if (channel == Channel::BROADCAST && broadcast_sink_) {
            auto msg = notification.to_broadcast(notifiable);
            broadcast_sink_(msg);
        } else if (channel == Channel::SLACK && slack_sink_) {
            auto msg = notification.to_slack(notifiable);
            msg.channel = notifiable.route_notification_for(Channel::SLACK);
            slack_sink_(msg);
        }
    }
};

// ---------------------------------------------------------------------------
// FakeNotification — test double
// ---------------------------------------------------------------------------
struct FakeNotificationRecord {
    std::string notifiable_id;
    std::string notifiable_type;
    std::string notification_type; // typeid name
    std::vector<std::string> channels;
};

class FakeNotification {
public:
    void send(const Notifiable &notifiable, const Notification &notification) {
        FakeNotificationRecord rec;
        rec.notifiable_id     = notifiable.notifiable_id();
        rec.notifiable_type   = notifiable.notifiable_type();
        rec.notification_type = typeid(notification).name();
        rec.channels          = notification.via(notifiable);
        sent_.push_back(std::move(rec));
    }

    void send_to_many(const std::vector<const Notifiable *> &notifiables,
                      const Notification &notification) {
        for (auto *n : notifiables) send(*n, notification);
    }

    void queue(const Notifiable &notifiable, const Notification &notification,
               int64_t delay_seconds = 0) {
        QueuedNotification qn;
        qn.notifiable_id     = notifiable.notifiable_id();
        qn.notifiable_type   = notifiable.notifiable_type();
        qn.notification_type = typeid(notification).name();
        qn.channels          = notification.via(notifiable);
        qn.delay_seconds     = delay_seconds;
        queued_.push_back(std::move(qn));
    }

    void later(int64_t delay_seconds, const Notifiable &notifiable,
               const Notification &notification) {
        queue(notifiable, notification, delay_seconds);
    }

    // ---- sent assertions ----
    void assert_sent_to(const std::string &notifiable_id,
                        const std::string &notification_type_substr) const {
        for (auto &r : sent_)
            if (r.notifiable_id == notifiable_id &&
                r.notification_type.find(notification_type_substr) != std::string::npos)
                return;
        throw std::logic_error("Expected notification not sent to " + notifiable_id);
    }

    void assert_nothing_sent() const {
        if (!sent_.empty())
            throw std::logic_error("Expected no notifications, but " +
                                   std::to_string(sent_.size()) + " were sent");
    }

    bool was_sent_to(const std::string &notifiable_id) const {
        for (auto &r : sent_)
            if (r.notifiable_id == notifiable_id) return true;
        return false;
    }

    std::size_t sent_count() const { return sent_.size(); }
    const std::vector<FakeNotificationRecord> &sent() const { return sent_; }

    // ---- queued assertions ----
    void assert_queued_to(const std::string &notifiable_id,
                          const std::string &notification_type_substr = "") const {
        for (auto &r : queued_)
            if (r.notifiable_id == notifiable_id &&
                (notification_type_substr.empty() ||
                 r.notification_type.find(notification_type_substr) != std::string::npos))
                return;
        throw std::logic_error("Expected notification not queued for " + notifiable_id);
    }

    void assert_nothing_queued() const {
        if (!queued_.empty())
            throw std::logic_error("Expected no queued notifications, but " +
                                   std::to_string(queued_.size()) + " were queued");
    }

    bool was_queued_to(const std::string &notifiable_id) const {
        for (auto &r : queued_)
            if (r.notifiable_id == notifiable_id) return true;
        return false;
    }

    std::size_t queued_count() const { return queued_.size(); }
    const std::vector<QueuedNotification> &queued() const { return queued_; }

    void reset() { sent_.clear(); queued_.clear(); }

private:
    std::vector<FakeNotificationRecord> sent_;
    std::vector<QueuedNotification>     queued_;
};

// ---------------------------------------------------------------------------
// Notification static facade
// ---------------------------------------------------------------------------
class Notification_ {
public:
    static NotificationSender &sender() {
        static NotificationSender instance;
        return instance;
    }

    static void send(const Notifiable &notifiable, const Notification &n) {
        sender().send(notifiable, n);
    }

    static void send_to_many(const std::vector<const Notifiable *> &ns, const Notification &n) {
        sender().send_to_many(ns, n);
    }

    static void queue(const Notifiable &notifiable, const Notification &n,
                      int64_t delay_seconds = 0) {
        sender().queue(notifiable, n, delay_seconds);
    }

    static void later(int64_t delay_seconds, const Notifiable &notifiable,
                      const Notification &n) {
        sender().later(delay_seconds, notifiable, n);
    }

    static std::size_t process_queue() { return sender().process_queue(); }
};

} // namespace caramel
