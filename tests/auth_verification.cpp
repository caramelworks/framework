// tests/auth_verification.cpp — email verification workflow tests
#include <caramel/auth/verification.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel::auth;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Concrete user satisfying Verifiable concept via MustVerifyEmail mixin
// ---------------------------------------------------------------------------
struct AppUser : MustVerifyEmail {
    std::string id;
    std::string email;

    AppUser(std::string id_, std::string email_)
        : id(std::move(id_)), email(std::move(email_)) {}

    std::string auth_id()    const { return id; }
    std::string auth_email() const { return email; }
};

static_assert(Verifiable<AppUser>, "AppUser satisfies Verifiable concept");

// Simple identity hasher/checker for testing (not secure)
static std::string identity_hash(const std::string &s) { return "H:" + s; }
static bool identity_check(const std::string &plain, const std::string &hashed) {
    return "H:" + plain == hashed;
}

// ---------------------------------------------------------------------------

static void test_must_verify_email_mixin() {
    std::cout << "--- MustVerifyEmail mixin ---\n";
    AppUser user("1", "alice@example.com");
    require(!user.has_verified_email(),       "new user: not verified");
    require(user.email_verified_at.empty(),   "verified_at: empty");
    require(user.email_is_unverified(),       "email_is_unverified: true");

    user.mark_email_as_verified();
    require(user.has_verified_email(),        "after mark: verified");
    require(!user.email_verified_at.empty(),  "verified_at: set");
    require(!user.email_is_unverified(),      "email_is_unverified: false");
}

static void test_verification_store() {
    std::cout << "--- VerificationStore ---\n";
    VerificationStore store;

    require(!store.has("user-1"),                   "store: empty");
    store.store("user-1", "hash:token123");
    require(store.has("user-1"),                    "store: has after store");
    require(store.get_hash("user-1") == "hash:token123", "store: correct hash");

    store.remove("user-1");
    require(!store.has("user-1"),                   "store: removed");
    require(!store.get_hash("user-1").has_value(),  "store: get after remove = nullopt");
}

static void test_email_verifier_send() {
    std::cout << "--- EmailVerifier::send_verification ---\n";
    VerificationStore store;
    std::vector<std::pair<std::string,std::string>> mail_log; // {email, url}

    EmailVerifier<AppUser> verifier(
        identity_hash, identity_check,
        [&mail_log](const std::string &email, const std::string &url) {
            mail_log.push_back({email, url});
        },
        store
    );

    AppUser user("10", "bob@example.com");
    verifier.send_verification(user);

    require(mail_log.size() == 1,                 "1 mail sent");
    require(mail_log[0].first == "bob@example.com", "sent to correct email");
    require(!mail_log[0].second.empty(),          "URL not empty");
    require(store.has("10"),                      "token stored");
}

static void test_email_verifier_verify() {
    std::cout << "--- EmailVerifier::verify ---\n";
    VerificationStore store;
    std::string sent_url;

    EmailVerifier<AppUser> verifier(
        identity_hash, identity_check,
        [&sent_url](const std::string &, const std::string &url) { sent_url = url; },
        store
    );

    AppUser user("20", "carol@example.com");
    verifier.send_verification(user, [](const std::string &uid, const std::string &token) {
        return "/verify/" + uid + "/" + token;
    });

    // Extract token from URL
    std::string prefix = "/verify/20/";
    require(sent_url.substr(0, prefix.size()) == prefix, "URL has correct prefix");
    std::string token = sent_url.substr(prefix.size());

    require(!user.has_verified_email(), "not yet verified");
    bool ok = verifier.verify(user, token);
    require(ok,                         "verify returns true");
    require(user.has_verified_email(),  "user now verified");
    require(!store.has("20"),           "token removed after verify");
}

static void test_email_verifier_wrong_token() {
    std::cout << "--- EmailVerifier: wrong token ---\n";
    VerificationStore store;

    EmailVerifier<AppUser> verifier(
        identity_hash, identity_check,
        [](const std::string &, const std::string &) {},
        store
    );

    AppUser user("30", "dave@example.com");
    verifier.send_verification(user);

    bool ok = verifier.verify(user, "wrong-token-xyz");
    require(!ok,                         "wrong token: verify returns false");
    require(!user.has_verified_email(),  "wrong token: user not verified");
    require(store.has("30"),             "wrong token: token still in store");
}

static void test_email_verifier_already_verified() {
    std::cout << "--- EmailVerifier: already verified ---\n";
    VerificationStore store;

    EmailVerifier<AppUser> verifier(
        identity_hash, identity_check,
        [](const std::string &, const std::string &) {},
        store
    );

    AppUser user("40", "eve@example.com");
    user.mark_email_as_verified();

    bool ok = verifier.verify(user, "any-token");
    require(ok, "already verified returns true (idempotent)");
}

static void test_email_verifier_resend() {
    std::cout << "--- EmailVerifier::resend ---\n";
    VerificationStore store;
    int mail_count = 0;

    EmailVerifier<AppUser> verifier(
        identity_hash, identity_check,
        [&](const std::string &, const std::string &) { ++mail_count; },
        store
    );

    AppUser user("50", "frank@example.com");
    verifier.send_verification(user);
    require(mail_count == 1, "first send");
    verifier.resend(user);
    require(mail_count == 2, "resend: second mail");

    // Resend on verified user should throw
    user.mark_email_as_verified();
    bool threw = false;
    try { verifier.resend(user); }
    catch (const std::logic_error &) { threw = true; }
    require(threw, "resend on verified user throws");
}

static void test_fake_verifier_basic() {
    std::cout << "--- FakeEmailVerifier basic ---\n";
    FakeEmailVerifier<AppUser> fake;
    fake.assert_nothing_sent();

    AppUser user("60", "grace@example.com");
    fake.send_verification(user);

    require(fake.sent_count() == 1,              "1 sent");
    require(fake.was_sent_to("grace@example.com"), "sent to grace");
    fake.assert_sent_to("grace@example.com");

    auto token = fake.pending_token("60");
    require(token.has_value(),                   "pending token exists");
}

static void test_fake_verifier_verify() {
    std::cout << "--- FakeEmailVerifier::verify ---\n";
    FakeEmailVerifier<AppUser> fake;
    AppUser user("70", "heidi@example.com");
    fake.send_verification(user);

    auto token = fake.pending_token("70");
    require(token.has_value(), "token available");

    require(!user.has_verified_email(), "not yet verified");
    bool ok = fake.verify(user, *token);
    require(ok,                         "verify: success");
    require(user.has_verified_email(),  "now verified");
    require(!fake.pending_token("70").has_value(), "token consumed");
}

static void test_fake_verifier_wrong_token() {
    std::cout << "--- FakeEmailVerifier: wrong token ---\n";
    FakeEmailVerifier<AppUser> fake;
    AppUser user("80", "ivan@example.com");
    fake.send_verification(user);

    bool ok = fake.verify(user, "wrong-fake-token");
    require(!ok,                         "wrong token: false");
    require(!user.has_verified_email(),  "not verified");
}

static void test_fake_verifier_reset() {
    std::cout << "--- FakeEmailVerifier reset ---\n";
    FakeEmailVerifier<AppUser> fake;
    AppUser user("90", "judy@example.com");
    fake.send_verification(user);
    require(fake.sent_count() == 1, "1 before reset");
    fake.reset();
    require(fake.sent_count() == 0, "0 after reset");
    fake.assert_nothing_sent();
}

static void test_verified_guard_helpers() {
    std::cout << "--- assert_email_verified guard ---\n";
    AppUser unverified("91", "k@example.com");
    AppUser verified("92", "l@example.com");
    verified.mark_email_as_verified();

    require(requires_verified_email(verified),    "verified: guard passes");
    require(!requires_verified_email(unverified), "unverified: guard fails");

    bool threw = false;
    try { assert_email_verified(unverified); }
    catch (const EmailNotVerifiedException &) { threw = true; }
    require(threw, "assert_email_verified throws for unverified");

    // No throw for verified user
    assert_email_verified(verified);
    require(true, "assert_email_verified: no throw for verified");
}

static void test_verifiable_concept() {
    std::cout << "--- Verifiable concept ---\n";
    static_assert(Verifiable<AppUser>, "AppUser satisfies Verifiable");

    struct NotVerifiable { std::string id; };
    static_assert(!Verifiable<NotVerifiable>, "plain struct not Verifiable");

    require(true, "Verifiable concept verified");
}

int main() {
    test_must_verify_email_mixin();
    test_verification_store();
    test_email_verifier_send();
    test_email_verifier_verify();
    test_email_verifier_wrong_token();
    test_email_verifier_already_verified();
    test_email_verifier_resend();
    test_fake_verifier_basic();
    test_fake_verifier_verify();
    test_fake_verifier_wrong_token();
    test_fake_verifier_reset();
    test_verified_guard_helpers();
    test_verifiable_concept();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
