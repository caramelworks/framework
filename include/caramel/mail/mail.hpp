// include/caramel/mail/mail.hpp
// Laravel-compatible mail: Mailable, Address, Attachment, MailManager, FakeMail
#pragma once
#include <deque>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// Address — an email address with optional display name
// ---------------------------------------------------------------------------
struct Address {
    std::string email;
    std::string name;

    explicit Address(std::string email_, std::string name_ = "")
        : email(std::move(email_)), name(std::move(name_)) {}

    std::string formatted() const {
        if (name.empty()) return email;
        return name + " <" + email + ">";
    }
};

// ---------------------------------------------------------------------------
// Attachment — a file or raw content attachment
// ---------------------------------------------------------------------------
struct Attachment {
    enum class Type { FILE, RAW };

    Type        type{Type::FILE};
    std::string path;         // for FILE attachments
    std::string content;      // for RAW attachments
    std::string filename;     // display name
    std::string mime;         // e.g. "application/pdf"

    static Attachment from_path(std::string p, std::string name = "") {
        Attachment a;
        a.type     = Type::FILE;
        a.path     = std::move(p);
        a.filename = name.empty()
                     ? std::filesystem::path(a.path).filename().string()
                     : std::move(name);
        return a;
    }

    static Attachment from_data(std::string data, std::string name,
                                std::string mime_type = "application/octet-stream") {
        Attachment a;
        a.type     = Type::RAW;
        a.content  = std::move(data);
        a.filename = std::move(name);
        a.mime     = std::move(mime_type);
        return a;
    }

    Attachment &as(std::string name) { filename = std::move(name); return *this; }
    Attachment &with_mime(std::string m) { mime = std::move(m); return *this; }
};

// ---------------------------------------------------------------------------
// MailContent — rich content returned by Mailable::content()
// ---------------------------------------------------------------------------
struct MailContent {
    std::string text;      // plain-text body
    std::string html;      // HTML body (optional)
    std::string markdown;  // markdown body (optional)

    // Fluent builders
    static MailContent plain(std::string t) { MailContent c; c.text = std::move(t); return c; }
    static MailContent html_(std::string h) { MailContent c; c.html = std::move(h); return c; }
    static MailContent markdown_(std::string m) { MailContent c; c.markdown = std::move(m); return c; }
};

// ---------------------------------------------------------------------------
// Envelope — message headers (to/cc/bcc/reply-to/subject/tags/metadata)
// ---------------------------------------------------------------------------
struct Envelope {
    std::optional<Address>  from;
    std::vector<Address>    to;
    std::vector<Address>    cc;
    std::vector<Address>    bcc;
    std::vector<Address>    reply_to;
    std::string             subject;
    std::vector<std::string> tags;
    std::unordered_map<std::string,std::string> metadata;

    Envelope &from_(Address a)       { from = std::move(a); return *this; }
    Envelope &to_(Address a)         { to.push_back(std::move(a)); return *this; }
    Envelope &cc_(Address a)         { cc.push_back(std::move(a)); return *this; }
    Envelope &bcc_(Address a)        { bcc.push_back(std::move(a)); return *this; }
    Envelope &reply_to_(Address a)   { reply_to.push_back(std::move(a)); return *this; }
    Envelope &subject_(std::string s){ subject = std::move(s); return *this; }
    Envelope &tag(std::string t)     { tags.push_back(std::move(t)); return *this; }
    Envelope &with(std::string k, std::string v) { metadata[k] = v; return *this; }
};

// ---------------------------------------------------------------------------
// SentMail — record of a dispatched mailable (for fakes / logging)
// ---------------------------------------------------------------------------
struct SentMail {
    Envelope                envelope;
    MailContent             content;
    std::vector<Attachment> attachments;
    std::string             mailable_class;
};

// ---------------------------------------------------------------------------
// Mailable — base class (abstract); users subclass and override envelope/content
// ---------------------------------------------------------------------------
class Mailable {
public:
    virtual ~Mailable() = default;

    virtual Envelope    envelope() const = 0;
    virtual MailContent content()  const = 0;

    virtual std::vector<Attachment> attachments() const { return {}; }

    // Fluent header overrides (applied after envelope())
    Mailable &to(Address a)       { extra_to_.push_back(std::move(a)); return *this; }
    Mailable &cc(Address a)       { extra_cc_.push_back(std::move(a)); return *this; }
    Mailable &bcc(Address a)      { extra_bcc_.push_back(std::move(a)); return *this; }
    Mailable &from(Address a)     { override_from_ = std::move(a); return *this; }
    Mailable &subject(std::string s) { override_subject_ = std::move(s); return *this; }

    // Build resolved Envelope (merge overrides)
    Envelope resolved_envelope() const {
        Envelope env = envelope();
        if (override_from_)    env.from    = *override_from_;
        if (!override_subject_.empty()) env.subject = override_subject_;
        for (auto &a : extra_to_)  env.to.push_back(a);
        for (auto &a : extra_cc_)  env.cc.push_back(a);
        for (auto &a : extra_bcc_) env.bcc.push_back(a);
        return env;
    }

protected:
    std::optional<Address>  override_from_;
    std::string             override_subject_;
    std::vector<Address>    extra_to_, extra_cc_, extra_bcc_;
};

// ---------------------------------------------------------------------------
// MailTransport — interface for delivering mail
// ---------------------------------------------------------------------------
class MailTransport {
public:
    virtual ~MailTransport() = default;
    virtual void send(const SentMail &mail) = 0;
};

// ---------------------------------------------------------------------------
// NullTransport — discards mail (testing / dev)
// ---------------------------------------------------------------------------
class NullTransport : public MailTransport {
public:
    void send(const SentMail &) override {}
};

// ---------------------------------------------------------------------------
// LogTransport — logs a formatted summary to a sink
// ---------------------------------------------------------------------------
class LogTransport : public MailTransport {
public:
    using LogSink = std::function<void(const std::string &)>;
    explicit LogTransport(LogSink sink) : sink_(std::move(sink)) {}

    void send(const SentMail &mail) override {
        std::string msg = "[Mail] To: ";
        for (auto &a : mail.envelope.to) msg += a.formatted() + " ";
        msg += "| Subject: " + mail.envelope.subject;
        sink_(msg);
    }

private:
    LogSink sink_;
};

// ---------------------------------------------------------------------------
// Mail events — simple callback hooks fired around delivery
// ---------------------------------------------------------------------------
struct MessageSending {
    const SentMail *mail{nullptr};
};
struct MessageSent {
    const SentMail *mail{nullptr};
};

// ---------------------------------------------------------------------------
// QueuedMail — a mailable pending delivery
// ---------------------------------------------------------------------------
struct QueuedMail {
    SentMail mail;
    int64_t  delay_seconds{0}; // 0 = immediate; stored for inspection/fakes
};

// ---------------------------------------------------------------------------
// Extended MailManager — adds queue/later/events
// ---------------------------------------------------------------------------
class MailManager {
public:
    using SendingHook = std::function<void(const MessageSending &)>;
    using SentHook    = std::function<void(const MessageSent &)>;

    explicit MailManager(std::unique_ptr<MailTransport> transport = nullptr)
        : transport_(std::move(transport)) {
        if (!transport_) transport_ = std::make_unique<NullTransport>();
    }

    void set_transport(std::unique_ptr<MailTransport> t) { transport_ = std::move(t); }
    void always_from(Address a) { default_from_ = std::move(a); }

    // Event hooks
    void on_sending(SendingHook h) { sending_hooks_.push_back(std::move(h)); }
    void on_sent(SentHook h)       { sent_hooks_.push_back(std::move(h)); }

    void send(const Mailable &mailable) {
        SentMail mail = build(mailable);
        MessageSending ev_before{&mail};
        for (auto &h : sending_hooks_) h(ev_before);
        transport_->send(mail);
        MessageSent ev_after{&mail};
        for (auto &h : sent_hooks_) h(ev_after);
    }

    // Queue for later delivery
    void queue(const Mailable &mailable, int64_t delay_seconds = 0) {
        QueuedMail qm;
        qm.mail = build(mailable);
        qm.delay_seconds = delay_seconds;
        queue_.push_back(std::move(qm));
    }

    void later(int64_t delay_seconds, const Mailable &mailable) {
        queue(mailable, delay_seconds);
    }

    // Process all queued messages
    std::size_t process_queue() {
        std::size_t count = 0;
        while (!queue_.empty()) {
            SentMail mail = std::move(queue_.front().mail);
            queue_.pop_front();
            MessageSending ev_before{&mail};
            for (auto &h : sending_hooks_) h(ev_before);
            transport_->send(mail);
            MessageSent ev_after{&mail};
            for (auto &h : sent_hooks_) h(ev_after);
            ++count;
        }
        return count;
    }

    std::size_t queued_count() const { return queue_.size(); }
    const std::deque<QueuedMail> &queued() const { return queue_; }

private:
    std::unique_ptr<MailTransport>  transport_;
    std::optional<Address>          default_from_;
    std::deque<QueuedMail>          queue_;
    std::vector<SendingHook>        sending_hooks_;
    std::vector<SentHook>           sent_hooks_;

    SentMail build(const Mailable &mailable) const {
        SentMail mail;
        mail.mailable_class = typeid(mailable).name();
        mail.envelope       = mailable.resolved_envelope();
        mail.content        = mailable.content();
        mail.attachments    = mailable.attachments();
        if (!mail.envelope.from && default_from_)
            mail.envelope.from = default_from_;
        return mail;
    }
};

// ---------------------------------------------------------------------------
// FakeMail — test double; records sent AND queued mailables
// ---------------------------------------------------------------------------
class FakeMail {
public:
    void send(const Mailable &mailable) {
        SentMail mail;
        mail.mailable_class = typeid(mailable).name();
        mail.envelope       = mailable.resolved_envelope();
        mail.content        = mailable.content();
        mail.attachments    = mailable.attachments();
        sent_.push_back(std::move(mail));
    }

    void queue(const Mailable &mailable, int64_t delay_seconds = 0) {
        QueuedMail qm;
        qm.mail.mailable_class = typeid(mailable).name();
        qm.mail.envelope       = mailable.resolved_envelope();
        qm.mail.content        = mailable.content();
        qm.mail.attachments    = mailable.attachments();
        qm.delay_seconds       = delay_seconds;
        queued_.push_back(std::move(qm));
    }

    void later(int64_t delay_seconds, const Mailable &mailable) {
        queue(mailable, delay_seconds);
    }

    // ---- sent assertions ----
    void assert_sent(const std::string &class_substr) const {
        for (auto &m : sent_)
            if (m.mailable_class.find(class_substr) != std::string::npos) return;
        throw std::logic_error("FakeMail: not sent: " + class_substr);
    }

    void assert_sent_to(const std::string &email) const {
        for (auto &m : sent_)
            for (auto &a : m.envelope.to)
                if (a.email == email) return;
        throw std::logic_error("FakeMail: not sent to: " + email);
    }

    void assert_nothing_sent() const {
        if (!sent_.empty())
            throw std::logic_error("FakeMail: expected nothing sent, got "
                                   + std::to_string(sent_.size()));
    }

    bool was_sent_to(const std::string &email) const {
        for (auto &m : sent_)
            for (auto &a : m.envelope.to)
                if (a.email == email) return true;
        return false;
    }

    std::size_t sent_count() const { return sent_.size(); }
    const std::vector<SentMail> &sent() const { return sent_; }

    // ---- queued assertions ----
    void assert_queued(const std::string &class_substr) const {
        for (auto &qm : queued_)
            if (qm.mail.mailable_class.find(class_substr) != std::string::npos) return;
        throw std::logic_error("FakeMail: not queued: " + class_substr);
    }

    void assert_queued_to(const std::string &email) const {
        for (auto &qm : queued_)
            for (auto &a : qm.mail.envelope.to)
                if (a.email == email) return;
        throw std::logic_error("FakeMail: not queued to: " + email);
    }

    void assert_nothing_queued() const {
        if (!queued_.empty())
            throw std::logic_error("FakeMail: expected nothing queued, got "
                                   + std::to_string(queued_.size()));
    }

    bool was_queued_to(const std::string &email) const {
        for (auto &qm : queued_)
            for (auto &a : qm.mail.envelope.to)
                if (a.email == email) return true;
        return false;
    }

    std::size_t queued_count() const { return queued_.size(); }
    const std::vector<QueuedMail> &queued() const { return queued_; }

    void reset() { sent_.clear(); queued_.clear(); }

private:
    std::vector<SentMail>    sent_;
    std::vector<QueuedMail>  queued_;
};

// ---------------------------------------------------------------------------
// Mail static facade (global singleton MailManager)
// ---------------------------------------------------------------------------
class Mail {
public:
    static MailManager &manager() {
        static MailManager instance;
        return instance;
    }
    static void send(const Mailable &m)                         { manager().send(m); }
    static void queue(const Mailable &m, int64_t delay = 0)     { manager().queue(m, delay); }
    static void later(int64_t delay, const Mailable &m)         { manager().later(delay, m); }
    static std::size_t process_queue()                          { return manager().process_queue(); }
};

} // namespace caramel
