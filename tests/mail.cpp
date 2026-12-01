// tests/mail.cpp — unit tests for Mailable, Envelope, Attachment, MailManager, FakeMail
#include <caramel/mail/mail.hpp>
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
// Concrete Mailables
// ---------------------------------------------------------------------------

struct WelcomeMail : Mailable {
    std::string user_email;
    std::string user_name;

    WelcomeMail(std::string email, std::string name)
        : user_email(std::move(email)), user_name(std::move(name)) {}

    Envelope envelope() const override {
        return Envelope{}
            .from_(Address("noreply@example.com", "Example"))
            .to_(Address(user_email, user_name))
            .subject_("Welcome to Example!");
    }

    MailContent content() const override {
        return MailContent::plain("Hello, " + user_name + "! Welcome aboard.");
    }
};

struct InvoiceMail : Mailable {
    std::string customer_email;
    std::string invoice_number;
    std::string pdf_path;

    InvoiceMail(std::string email, std::string inv, std::string pdf = "")
        : customer_email(std::move(email))
        , invoice_number(std::move(inv))
        , pdf_path(std::move(pdf)) {}

    Envelope envelope() const override {
        return Envelope{}
            .from_(Address("billing@example.com"))
            .to_(Address(customer_email))
            .subject_("Invoice " + invoice_number)
            .tag("invoice")
            .with("invoice_number", invoice_number);
    }

    MailContent content() const override {
        return MailContent::html_("<p>Your invoice " + invoice_number + " is attached.</p>");
    }

    std::vector<Attachment> attachments() const override {
        if (pdf_path.empty()) return {};
        return { Attachment::from_path(pdf_path) };
    }
};

struct RawDataMail : Mailable {
    Envelope envelope() const override {
        return Envelope{}.from_(Address("a@b.com")).to_(Address("c@d.com")).subject_("data");
    }
    MailContent content() const override { return MailContent::plain("body"); }
    std::vector<Attachment> attachments() const override {
        return { Attachment::from_data("CSV,data", "report.csv", "text/csv") };
    }
};

// ---------------------------------------------------------------------------

static void test_address_formatting() {
    std::cout << "--- Address formatting ---\n";
    Address plain("user@example.com");
    Address named("user@example.com", "John Doe");
    require(plain.formatted() == "user@example.com",         "plain address");
    require(named.formatted() == "John Doe <user@example.com>", "named address");
}

static void test_envelope_builders() {
    std::cout << "--- Envelope builders ---\n";
    Envelope env;
    env.from_(Address("a@b.com"))
       .to_(Address("c@d.com"))
       .cc_(Address("e@f.com"))
       .bcc_(Address("g@h.com"))
       .reply_to_(Address("r@r.com"))
       .subject_("Test")
       .tag("transactional")
       .with("key", "value");

    require(env.from.has_value() && env.from->email == "a@b.com", "from set");
    require(env.to.size() == 1 && env.to[0].email == "c@d.com",   "to set");
    require(env.cc.size() == 1,   "cc set");
    require(env.bcc.size() == 1,  "bcc set");
    require(env.reply_to.size() == 1, "reply_to set");
    require(env.subject == "Test",    "subject set");
    require(env.tags[0] == "transactional", "tag set");
    require(env.metadata.at("key") == "value", "metadata set");
}

static void test_mailable_basic() {
    std::cout << "--- Mailable basic ---\n";
    WelcomeMail mail("alice@example.com", "Alice");
    auto env = mail.resolved_envelope();
    require(env.to[0].email   == "alice@example.com", "to correct");
    require(env.subject       == "Welcome to Example!", "subject correct");
    require(env.from.has_value() && env.from->email == "noreply@example.com", "from correct");
    require(mail.content().text.find("Alice") != std::string::npos, "content has name");
}

static void test_mailable_overrides() {
    std::cout << "--- Mailable fluent overrides ---\n";
    WelcomeMail mail("alice@example.com", "Alice");
    mail.subject("Overridden Subject")
        .cc(Address("cc@example.com"))
        .bcc(Address("bcc@example.com"));

    auto env = mail.resolved_envelope();
    require(env.subject == "Overridden Subject", "subject overridden");
    require(env.cc.size()  == 1, "cc added");
    require(env.bcc.size() == 1, "bcc added");
}

static void test_attachment_from_path() {
    std::cout << "--- Attachment from_path ---\n";
    auto a = Attachment::from_path("/tmp/invoice.pdf");
    require(a.type == Attachment::Type::FILE, "type FILE");
    require(a.filename == "invoice.pdf",      "filename extracted from path");
    require(a.path     == "/tmp/invoice.pdf", "path stored");

    auto b = Attachment::from_path("/tmp/file.txt", "custom.txt");
    require(b.filename == "custom.txt", "custom filename");
}

static void test_attachment_from_data() {
    std::cout << "--- Attachment from_data ---\n";
    auto a = Attachment::from_data("hello,world", "export.csv", "text/csv");
    require(a.type     == Attachment::Type::RAW, "type RAW");
    require(a.content  == "hello,world",          "content stored");
    require(a.filename == "export.csv",            "filename stored");
    require(a.mime     == "text/csv",              "mime stored");
}

static void test_mail_content_types() {
    std::cout << "--- MailContent types ---\n";
    auto t = MailContent::plain("plain text");
    require(t.text == "plain text" && t.html.empty(), "text content");

    auto h = MailContent::html_("<b>html</b>");
    require(h.html == "<b>html</b>" && h.text.empty(), "html content");

    auto m = MailContent::markdown_("# Heading");
    require(m.markdown == "# Heading", "markdown content");
}

static void test_mail_manager_send() {
    std::cout << "--- MailManager send ---\n";
    std::vector<std::string> log;
    MailManager mgr(std::make_unique<LogTransport>([&log](const std::string &s) {
        log.push_back(s);
    }));

    WelcomeMail mail("bob@example.com", "Bob");
    mgr.send(mail);
    require(log.size() == 1,                         "1 log entry");
    require(log[0].find("bob@example.com") != std::string::npos, "to in log");
    require(log[0].find("Welcome") != std::string::npos,         "subject in log");
}

static void test_mail_manager_default_from() {
    std::cout << "--- MailManager always_from ---\n";
    SentMail captured;
    class CaptureTrans : public MailTransport {
    public:
        SentMail *out;
        void send(const SentMail &m) override { *out = m; }
    };
    auto trans = std::make_unique<CaptureTrans>();
    trans->out = &captured;

    MailManager mgr(std::move(trans));
    mgr.always_from(Address("default@example.com", "Default"));

    struct NoFromMail : Mailable {
        Envelope envelope() const override {
            return Envelope{}.to_(Address("x@y.com")).subject_("test");
        }
        MailContent content() const override { return MailContent::plain("hi"); }
    };

    NoFromMail m;
    mgr.send(m);
    require(captured.envelope.from.has_value(), "from filled by manager");
    require(captured.envelope.from->email == "default@example.com", "default from email");
}

static void test_invoice_attachments() {
    std::cout << "--- Invoice with attachment ---\n";
    InvoiceMail mail("customer@example.com", "INV-001", "/tmp/inv.pdf");
    auto atts = mail.attachments();
    require(atts.size() == 1,            "1 attachment");
    require(atts[0].filename == "inv.pdf","attachment filename");
    require(mail.envelope().tags[0] == "invoice", "tagged invoice");
    require(mail.envelope().metadata.at("invoice_number") == "INV-001", "metadata");
}

// ---------------------------------------------------------------------------
// FakeMail tests
// ---------------------------------------------------------------------------

static void test_fake_mail_basic() {
    std::cout << "--- FakeMail basic ---\n";
    FakeMail fake;
    fake.assert_nothing_sent();

    WelcomeMail mail("alice@example.com", "Alice");
    fake.send(mail);
    require(fake.sent_count() == 1, "1 sent");
    require(fake.was_sent_to("alice@example.com"), "sent to alice");
}

static void test_fake_mail_assert_sent() {
    std::cout << "--- FakeMail assert_sent ---\n";
    FakeMail fake;
    WelcomeMail mail("x@y.com", "X");
    fake.send(mail);

    fake.assert_sent("Welcome");   // substring match on class name
    fake.assert_sent_to("x@y.com");

    bool threw = false;
    try { fake.assert_sent("InvoiceMail"); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "throws for unsent class");
}

static void test_fake_mail_nothing_sent() {
    std::cout << "--- FakeMail assert_nothing_sent ---\n";
    FakeMail fake;
    WelcomeMail mail("x@y.com", "X");
    fake.send(mail);

    bool threw = false;
    try { fake.assert_nothing_sent(); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "throws when mail sent");
}

static void test_fake_mail_reset() {
    std::cout << "--- FakeMail reset ---\n";
    FakeMail fake;
    WelcomeMail mail("x@y.com", "X");
    fake.send(mail);
    require(fake.sent_count() == 1, "1 before reset");
    fake.reset();
    require(fake.sent_count() == 0, "0 after reset");
    fake.assert_nothing_sent();
}

static void test_fake_mail_multiple() {
    std::cout << "--- FakeMail multiple ---\n";
    FakeMail fake;
    WelcomeMail m1("a@b.com", "A");
    InvoiceMail m2("c@d.com", "INV-2");
    fake.send(m1);
    fake.send(m2);
    require(fake.sent_count() == 2,          "2 sent");
    require(fake.was_sent_to("a@b.com"),     "sent to a");
    require(fake.was_sent_to("c@d.com"),     "sent to c");
    require(!fake.was_sent_to("x@y.com"),    "not sent to x");
}

static void test_raw_data_attachment() {
    std::cout << "--- RawDataMail attachment ---\n";
    RawDataMail mail;
    FakeMail fake;
    fake.send(mail);
    auto &atts = fake.sent()[0].attachments;
    require(atts.size() == 1,            "1 attachment");
    require(atts[0].content == "CSV,data","raw content");
    require(atts[0].mime    == "text/csv","mime type");
}

int main() {
    test_address_formatting();
    test_envelope_builders();
    test_mailable_basic();
    test_mailable_overrides();
    test_attachment_from_path();
    test_attachment_from_data();
    test_mail_content_types();
    test_mail_manager_send();
    test_mail_manager_default_from();
    test_invoice_attachments();

    test_fake_mail_basic();
    test_fake_mail_assert_sent();
    test_fake_mail_nothing_sent();
    test_fake_mail_reset();
    test_fake_mail_multiple();
    test_raw_data_attachment();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
