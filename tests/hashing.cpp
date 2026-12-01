#include <caramel/hashing/hash.hpp>
#include <cassert>
#include <iostream>
#include <string>

using caramel::Hash;
using caramel::HashException;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void test_make_format() {
    std::cout << "--- make format ---\n";
    std::string h = Hash::make("secret", 1000);
    require(h.starts_with("$pbkdf2-sha256$"), "hash starts with algorithm prefix");
    // $pbkdf2-sha256$<iters>$<salt>$<key> — 4 dollar-sign segments
    int dollars = 0;
    for (char c : h) if (c == '$') ++dollars;
    require(dollars == 4, "hash has 4 $ segments");
}

static void test_check_correct() {
    std::cout << "--- check correct password ---\n";
    std::string h = Hash::make("my-password", 1000);
    require(Hash::check("my-password", h), "correct password verifies");
}

static void test_check_wrong() {
    std::cout << "--- check wrong password ---\n";
    std::string h = Hash::make("my-password", 1000);
    require(!Hash::check("wrong-password", h), "wrong password rejected");
}

static void test_unique_hashes() {
    std::cout << "--- unique hashes (random salt) ---\n";
    std::string h1 = Hash::make("same", 1000);
    std::string h2 = Hash::make("same", 1000);
    require(h1 != h2, "two hashes of same password differ (random salt)");
}

static void test_needs_rehash_same() {
    std::cout << "--- needs_rehash: same iterations ---\n";
    std::string h = Hash::make("pw", 600'000);
    require(!Hash::needs_rehash(h, 600'000), "no rehash needed at same iterations");
}

static void test_needs_rehash_different() {
    std::cout << "--- needs_rehash: different iterations ---\n";
    std::string h = Hash::make("pw", 1000);
    require(Hash::needs_rehash(h, 600'000), "rehash needed when iterations differ");
}

static void test_needs_rehash_malformed() {
    std::cout << "--- needs_rehash: malformed hash ---\n";
    require(Hash::needs_rehash("not-a-hash"), "malformed hash needs rehash");
}

static void test_info() {
    std::cout << "--- info ---\n";
    std::string h = Hash::make("pw", 12345);
    auto inf = Hash::info(h);
    require(inf.algorithm == "pbkdf2-sha256", "algorithm is pbkdf2-sha256");
    require(inf.iterations == 12345, "iterations round-trip");
}

static void test_check_unsupported_format() {
    std::cout << "--- check: unsupported format throws ---\n";
    bool threw = false;
    try { Hash::check("pw", "$bcrypt$invalid"); }
    catch (const HashException &) { threw = true; }
    require(threw, "unsupported format throws HashException");
}

static void test_empty_password() {
    std::cout << "--- empty password ---\n";
    std::string h = Hash::make("", 1000);
    require(Hash::check("", h), "empty password verifies");
    require(!Hash::check("x", h), "non-empty rejected against empty hash");
}

static void test_unicode_password() {
    std::cout << "--- unicode password (UTF-8 bytes) ---\n";
    std::string pw = "\xC3\xA9l\xC3\xA8ve";  // "élève" in UTF-8
    std::string h = Hash::make(pw, 1000);
    require(Hash::check(pw, h), "UTF-8 password verifies");
    require(!Hash::check("eleve", h), "ASCII variant rejected");
}

int main() {
    test_make_format();
    test_check_correct();
    test_check_wrong();
    test_unique_hashes();
    test_needs_rehash_same();
    test_needs_rehash_different();
    test_needs_rehash_malformed();
    test_info();
    test_check_unsupported_format();
    test_empty_password();
    test_unicode_password();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
