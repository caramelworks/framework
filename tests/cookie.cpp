// tests/cookie.cpp — unit tests for caramel cookie support
#include <caramel/cookie/cookie.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------

static void test_cookie_to_header() {
    std::cout << "--- Cookie::to_header ---\n";
    Cookie c;
    c.name      = "session";
    c.value     = "abc123";
    c.path      = "/";
    c.secure    = true;
    c.http_only = true;
    c.same_site = SameSite::Lax;
    auto hdr = c.to_header();
    require(hdr.find("session=abc123") != std::string::npos, "name=value present");
    require(hdr.find("Path=/")        != std::string::npos, "Path present");
    require(hdr.find("Secure")        != std::string::npos, "Secure present");
    require(hdr.find("HttpOnly")      != std::string::npos, "HttpOnly present");
    require(hdr.find("SameSite=Lax")  != std::string::npos, "SameSite=Lax present");
}

static void test_cookie_max_age() {
    std::cout << "--- Cookie max_age and no-domain ---\n";
    Cookie c;
    c.name    = "token";
    c.value   = "v";
    c.max_age = 3600;
    c.secure  = false;
    c.http_only = false;
    auto hdr = c.to_header();
    require(hdr.find("Max-Age=3600") != std::string::npos, "Max-Age present");
    require(hdr.find("Secure") == std::string::npos,       "no Secure flag");
    require(hdr.find("HttpOnly") == std::string::npos,     "no HttpOnly flag");
}

static void test_cookie_samesite_strict() {
    std::cout << "--- Cookie SameSite=Strict ---\n";
    Cookie c;
    c.name      = "x";
    c.value     = "y";
    c.same_site = SameSite::Strict;
    auto hdr = c.to_header();
    require(hdr.find("SameSite=Strict") != std::string::npos, "SameSite=Strict");
}

static void test_signer_round_trip() {
    std::cout << "--- CookieSigner sign/verify ---\n";
    CookieSigner s("my-secret-key");
    std::string signed_val = s.sign("session", "user-id-42");
    require(signed_val.starts_with("s:"), "signed value has prefix");

    auto verified = s.verify("session", signed_val);
    require(verified.has_value(),         "verify succeeds");
    require(*verified == "user-id-42",    "original value recovered");
}

static void test_signer_tamper() {
    std::cout << "--- CookieSigner tamper detection ---\n";
    CookieSigner s("secret");
    auto sv = s.sign("tok", "value");
    // Tamper the last char
    sv.back() ^= 1;
    auto res = s.verify("tok", sv);
    require(!res.has_value(), "tampered value rejected");
}

static void test_signer_wrong_name() {
    std::cout << "--- CookieSigner wrong name ---\n";
    CookieSigner s("secret");
    auto sv = s.sign("tok", "value");
    auto res = s.verify("other", sv);
    require(!res.has_value(), "wrong name rejected");
}

static void test_jar_parse() {
    std::cout << "--- CookieJar parse ---\n";
    CookieJar jar;
    jar.parse("session=abc; csrf=xyz; foo=bar");
    require(jar.has("session"),                    "has session");
    require(jar.get_raw("session") == "abc",       "session=abc");
    require(jar.get_raw("csrf") == "xyz",          "csrf=xyz");
    require(jar.get_raw("foo") == "bar",           "foo=bar");
    require(!jar.has("missing"),                   "missing absent");
}

static void test_jar_unsigned_get() {
    std::cout << "--- CookieJar unsigned get ---\n";
    CookieJar jar;
    jar.parse("x=hello");
    auto v = jar.get("x");
    require(v.has_value(),   "value present");
    require(*v == "hello",   "correct value");
}

static void test_jar_signed() {
    std::cout << "--- CookieJar with signing ---\n";
    CookieJar jar(std::string{"signing-key"});

    // Queue a signed cookie
    Cookie c;
    c.name  = "token";
    c.value = "alice";
    jar.queue(c);

    auto hdrs = jar.response_headers();
    require(!hdrs.empty(), "queued cookie produces header");
    // The Set-Cookie header should contain the signed form s:alice.<mac>
    require(hdrs[0].find("s:alice.") != std::string::npos, "signed value in header");

    // Simulate a request with that signed value
    // Extract the value part from the header "token=s:alice.<mac>; ..."
    auto eq = hdrs[0].find('=');
    auto semi = hdrs[0].find(';');
    std::string raw_val = hdrs[0].substr(eq + 1, semi - eq - 1);

    CookieJar jar2(std::string{"signing-key"});
    jar2.parse("token=" + raw_val);
    auto got = jar2.get("token");
    require(got.has_value(),  "signed cookie verified on next request");
    require(*got == "alice",  "original value recovered via jar");
}

static void test_jar_forget() {
    std::cout << "--- CookieJar forget ---\n";
    CookieJar jar;
    jar.forget("session");
    auto hdrs = jar.response_headers();
    require(!hdrs.empty(), "forget produces header");
    require(hdrs[0].find("Max-Age=0") != std::string::npos, "Max-Age=0 for deletion");
    require(hdrs[0].find("session=") != std::string::npos, "cookie name present");
}

static void test_jar_queue_multiple() {
    std::cout << "--- CookieJar multiple queued ---\n";
    CookieJar jar;
    Cookie a; a.name = "a"; a.value = "1";
    Cookie b; b.name = "b"; b.value = "2";
    jar.queue(a); jar.queue(b);
    require(jar.queued().size() == 2, "two cookies queued");
    auto hdrs = jar.response_headers();
    require(hdrs.size() == 2, "two headers produced");
}

int main() {
    test_cookie_to_header();
    test_cookie_max_age();
    test_cookie_samesite_strict();
    test_signer_round_trip();
    test_signer_tamper();
    test_signer_wrong_name();
    test_jar_parse();
    test_jar_unsigned_get();
    test_jar_signed();
    test_jar_forget();
    test_jar_queue_multiple();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
