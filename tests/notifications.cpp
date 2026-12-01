// tests/notifications.cpp — unit tests for Notification channels, routing, dispatch
#include <caramel/notifications/notification.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Concrete notifiable
// ---------------------------------------------------------------------------
struct User : Notifiable {
    std::string id;
    std::string email;
    std::string slack_channel;

    explicit User(std::string id_, std::string email_)
        : id(std::move(id_)), email(std::move(email_)) {}

    std::string notifiable_id()   const override { return id; }
    std::string notifiable_type() const override { return "User"; }

    std::string route_notification_for(const std::string &channel) const override {
        if (channel == Channel::MAIL)  return email;
        if (channel == Channel::SLACK) return slack_channel;
        return "";
    }
};

// ---------------------------------------------------------------------------
// Concrete notifications
// ---------------------------------------------------------------------------
struct WelcomeNotification : Notification {
    std::vector<std::string> via(const Notifiable &) const override {
        return {Channel::MAIL};
    }
    MailMessage to_mail(const Notifiable &n) const override {
        MailMessage m;
        m.subject = "Welcome!";
        m.body    = "Hello, " + n.notifiable_id();
        return m;
    }
};

struct InvoiceNotification : Notification {
    std::string invoice_id;
    explicit InvoiceNotification(std::string id) : invoice_id(std::move(id)) {}

    std::vector<std::string> via(const Notifiable &) const override {
        return {Channel::MAIL, Channel::DATABASE};
    }
    MailMessage to_mail(const Notifiable &) const override {
        MailMessage m;
        m.subject = "Invoice #" + invoice_id;
        return m;
    }
    std::unordered_map<std::string,std::string> to_array(const Notifiable &) const override {
        return {{"invoice_id", invoice_id}};
    }
};

struct SlackNotification : Notification {
    std::vector<std::string> via(const Notifiable &) const override {
        return {Channel::SLACK};
    }
    SlackMessage to_slack(const Notifiable &) const override {
        SlackMessage m;
        m.text = "deployment done";
        return m;
    }
};

struct BroadcastNotification : Notification {
    std::vector<std::string> via(const Notifiable &) const override {
        return {Channel::BROADCAST};
    }
    BroadcastMessage to_broadcast(const Notifiable &n) const override {
        BroadcastMessage m;
        m.event_name = "user.event";
        m.payload["user_id"] = n.notifiable_id();
        m.channels.push_back("presence-user." + n.notifiable_id());
        return m;
    }
};

// ---------------------------------------------------------------------------

static void test_mail_channel() {
    std::cout << "--- Mail channel ---\n";
    User user("1", "alice@example.com");
    WelcomeNotification notif;

    std::string sent_to, sent_subj;
    NotificationSender sender;
    sender.set_mail_sink([&](const MailMessage &m) {
        sent_to   = m.to;
        sent_subj = m.subject;
    });
    sender.send(user, notif);
    require(sent_to   == "alice@example.com", "mail routed to user email");
    require(sent_subj == "Welcome!",           "mail subject correct");
}

static void test_database_channel() {
    std::cout << "--- Database channel ---\n";
    User user("42", "bob@example.com");
    InvoiceNotification notif("INV-007");

    std::vector<SentNotification> db;
    NotificationSender sender;
    sender.set_mail_sink([&](const MailMessage &) {});
    sender.set_database_sink([&](SentNotification &r) { db.push_back(r); });
    sender.send(user, notif);

    require(db.size() == 1, "one db record stored");
    require(db[0].notifiable_id == "42",          "notifiable_id correct");
    require(db[0].data.at("invoice_id") == "INV-007", "data stored correctly");
}

static void test_slack_channel() {
    std::cout << "--- Slack channel ---\n";
    User user("5", "carol@example.com");
    user.slack_channel = "#deploys";
    SlackNotification notif;

    std::string slack_text, slack_ch;
    NotificationSender sender;
    sender.set_slack_sink([&](const SlackMessage &m) {
        slack_text = m.text;
        slack_ch   = m.channel;
    });
    sender.send(user, notif);
    require(slack_text == "deployment done", "slack text correct");
    require(slack_ch   == "#deploys",        "slack channel routed");
}

static void test_broadcast_channel() {
    std::cout << "--- Broadcast channel ---\n";
    User user("7", "dave@example.com");
    BroadcastNotification notif;

    std::string event_name;
    std::vector<std::string> channels;
    NotificationSender sender;
    sender.set_broadcast_sink([&](const BroadcastMessage &m) {
        event_name = m.event_name;
        channels   = m.channels;
    });
    sender.send(user, notif);
    require(event_name == "user.event",         "broadcast event name");
    require(!channels.empty() && channels[0] == "presence-user.7", "broadcast channel");
}

static void test_multiple_channels() {
    std::cout << "--- Multiple channels ---\n";
    User user("10", "eve@example.com");
    InvoiceNotification notif("INV-100");

    int mail_count = 0, db_count = 0;
    NotificationSender sender;
    sender.set_mail_sink([&](const MailMessage &) { ++mail_count; });
    sender.set_database_sink([&](SentNotification &) { ++db_count; });
    sender.send(user, notif);
    require(mail_count == 1, "mail sent once");
    require(db_count   == 1, "db record once");
}

static void test_send_to_many() {
    std::cout << "--- send_to_many ---\n";
    User u1("1", "a@e.com"), u2("2", "b@e.com"), u3("3", "c@e.com");
    WelcomeNotification notif;

    int count = 0;
    NotificationSender sender;
    sender.set_mail_sink([&](const MailMessage &) { ++count; });
    sender.send_to_many({&u1, &u2, &u3}, notif);
    require(count == 3, "notification sent to all 3");
}

// ---------------------------------------------------------------------------
// FakeNotification tests
// ---------------------------------------------------------------------------

static void test_fake_basic() {
    std::cout << "--- FakeNotification basic ---\n";
    FakeNotification fake;
    User user("1", "a@e.com");
    WelcomeNotification notif;
    fake.send(user, notif);
    require(fake.sent_count() == 1,          "1 sent");
    require(fake.was_sent_to("1"),           "sent to user 1");
    require(!fake.was_sent_to("2"),          "not sent to user 2");
}

static void test_fake_assert_sent() {
    std::cout << "--- FakeNotification assert_sent_to ---\n";
    FakeNotification fake;
    User user("42", "x@e.com");
    WelcomeNotification notif;
    fake.send(user, notif);

    bool threw = false;
    try { fake.assert_sent_to("99", "WelcomeNotification"); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "throws when not sent to that id");

    // Should not throw for correct id (substring match on type name)
    fake.assert_sent_to("42", "Welcome");
    require(true, "assert_sent_to passes for correct id+type");
}

static void test_fake_assert_nothing() {
    std::cout << "--- FakeNotification assert_nothing_sent ---\n";
    FakeNotification fake;
    fake.assert_nothing_sent();

    User user("1", "a@e.com");
    WelcomeNotification notif;
    fake.send(user, notif);

    bool threw = false;
    try { fake.assert_nothing_sent(); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "throws when notifications were sent");
}

static void test_fake_reset() {
    std::cout << "--- FakeNotification reset ---\n";
    FakeNotification fake;
    User user("1", "a@e.com");
    WelcomeNotification notif;
    fake.send(user, notif);
    require(fake.sent_count() == 1, "1 sent before reset");
    fake.reset();
    require(fake.sent_count() == 0, "0 after reset");
    fake.assert_nothing_sent();
}

static void test_fake_multiple_notifiables() {
    std::cout << "--- FakeNotification send_to_many ---\n";
    FakeNotification fake;
    User u1("1", "a@e.com"), u2("2", "b@e.com");
    WelcomeNotification notif;
    fake.send_to_many({&u1, &u2}, notif);
    require(fake.sent_count() == 2, "2 records for 2 notifiables");
    require(fake.was_sent_to("1"), "sent to 1");
    require(fake.was_sent_to("2"), "sent to 2");
}

static void test_message_builders() {
    std::cout << "--- Message builders ---\n";
    MailMessage m;
    m.subject_("Hello").from_("noreply@example.com").line("Body text");
    require(m.subject == "Hello",               "MailMessage subject");
    require(m.from    == "noreply@example.com", "MailMessage from");
    require(m.lines.size() == 1,                "MailMessage lines");

    DatabaseMessage d;
    d.type_("invoice.paid").with("amount", "100");
    require(d.type == "invoice.paid",    "DatabaseMessage type");
    require(d.data.at("amount") == "100","DatabaseMessage data");

    BroadcastMessage b;
    b.on("channel-1").with("key", "val");
    require(b.channels[0] == "channel-1", "BroadcastMessage channel");
    require(b.payload.at("key") == "val","BroadcastMessage payload");
}

int main() {
    test_mail_channel();
    test_database_channel();
    test_slack_channel();
    test_broadcast_channel();
    test_multiple_channels();
    test_send_to_many();

    test_fake_basic();
    test_fake_assert_sent();
    test_fake_assert_nothing();
    test_fake_reset();
    test_fake_multiple_notifiables();
    test_message_builders();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
