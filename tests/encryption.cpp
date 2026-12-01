#include <caramel/encryption/encrypter.hpp>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void test_generate_key() {
    std::cout << "--- Encrypter::generate_key ---\n";
    auto k1 = Encrypter::generate_key();
    auto k2 = Encrypter::generate_key();
    require(k1.size() == 32, "key is 32 bytes");
    require(k1 != k2,        "two keys differ");
}

static void test_key_base64_roundtrip() {
    std::cout << "--- key_to_base64 / key_from_base64 roundtrip ---\n";
    auto key = Encrypter::generate_key();
    auto b64 = Encrypter::key_to_base64(key);
    auto back = Encrypter::key_from_base64(b64);
    require(back == key, "roundtrip equals original");
    require(!b64.empty(), "base64 is non-empty");
}

static void test_wrong_key_length() {
    std::cout << "--- wrong key length throws ---\n";
    bool threw = false;
    try { Encrypter e("short"); } catch (const EncryptionException &) { threw = true; }
    require(threw, "short key throws");

    threw = false;
    try { Encrypter e(std::string(33, 'x')); } catch (const EncryptionException &) { threw = true; }
    require(threw, "33-byte key throws");
}

static void test_encrypt_decrypt_basic() {
    std::cout << "--- basic encrypt/decrypt ---\n";
    Encrypter enc(Encrypter::generate_key());
    std::string plain = "Hello, Caramel!";
    auto cipher = enc.encrypt(plain);
    auto result = enc.decrypt(cipher);
    require(result == plain, "decrypt recovers plaintext");
    require(cipher != plain, "ciphertext differs from plaintext");
}

static void test_empty_plaintext() {
    std::cout << "--- empty plaintext ---\n";
    Encrypter enc(Encrypter::generate_key());
    auto cipher = enc.encrypt("");
    auto result = enc.decrypt(cipher);
    require(result.empty(), "empty plaintext roundtrips");
}

static void test_unicode_plaintext() {
    std::cout << "--- unicode plaintext ---\n";
    Encrypter enc(Encrypter::generate_key());
    std::string plain = "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88 \xf0\x9f\x94\x90"; // "日本語テスト 🔐"
    auto result = enc.decrypt(enc.encrypt(plain));
    require(result == plain, "unicode roundtrips");
}

static void test_ciphertext_is_different_each_time() {
    std::cout << "--- different IV each call ---\n";
    Encrypter enc(Encrypter::generate_key());
    auto c1 = enc.encrypt("same");
    auto c2 = enc.encrypt("same");
    require(c1 != c2, "different ciphertext for same plaintext");
    // But both decrypt correctly
    require(enc.decrypt(c1) == "same", "c1 decrypts");
    require(enc.decrypt(c2) == "same", "c2 decrypts");
}

static void test_wrong_key_fails() {
    std::cout << "--- wrong key fails decryption ---\n";
    Encrypter enc1(Encrypter::generate_key());
    Encrypter enc2(Encrypter::generate_key());
    auto cipher = enc1.encrypt("secret");
    bool threw = false;
    try { enc2.decrypt(cipher); } catch (const EncryptionException &) { threw = true; }
    require(threw, "wrong key throws EncryptionException");
}

static void test_tampered_ciphertext_fails() {
    std::cout << "--- tampered ciphertext fails authentication ---\n";
    Encrypter enc(Encrypter::generate_key());
    auto cipher = enc.encrypt("secret data");
    // Flip last byte of base64 (may change decoded ciphertext or tag)
    std::string tampered = cipher;
    tampered.back() = (tampered.back() == 'A') ? 'B' : 'A';
    bool threw = false;
    try { enc.decrypt(tampered); } catch (const EncryptionException &) { threw = true; }
    require(threw, "tampered ciphertext throws");
}

static void test_try_decrypt() {
    std::cout << "--- try_decrypt ---\n";
    Encrypter enc(Encrypter::generate_key());
    auto cipher = enc.encrypt("hello");
    std::string out;
    require(enc.try_decrypt(cipher, out), "try_decrypt succeeds");
    require(out == "hello", "try_decrypt output correct");

    Encrypter bad(Encrypter::generate_key());
    std::string bad_out;
    require(!bad.try_decrypt(cipher, bad_out), "try_decrypt returns false on failure");
}

static void test_key_rotation() {
    std::cout << "--- key rotation ---\n";
    Encrypter old_enc(Encrypter::generate_key());
    Encrypter new_enc(Encrypter::generate_key());

    auto cipher_old = old_enc.encrypt("rotate me");
    auto cipher_new = old_enc.rotate(cipher_old, new_enc);

    require(cipher_new != cipher_old, "rotated ciphertext differs");
    require(new_enc.decrypt(cipher_new) == "rotate me", "new key decrypts rotated");

    bool old_fails = false;
    try { old_enc.decrypt(cipher_new); } catch (const EncryptionException &) { old_fails = true; }
    require(old_fails, "old key cannot decrypt rotated ciphertext");
}

static void test_large_plaintext() {
    std::cout << "--- large plaintext ---\n";
    Encrypter enc(Encrypter::generate_key());
    std::string large(1024 * 1024, 'x'); // 1 MB
    large[500000] = 'y';
    auto result = enc.decrypt(enc.encrypt(large));
    require(result == large, "1MB plaintext roundtrips");
}

static void test_binary_data() {
    std::cout << "--- binary data (null bytes) ---\n";
    Encrypter enc(Encrypter::generate_key());
    std::string bin(256, '\0');
    for (int i = 0; i < 256; ++i) bin[i] = static_cast<char>(i);
    auto result = enc.decrypt(enc.encrypt(bin));
    require(result == bin, "binary data with null bytes roundtrips");
}

static void test_base64_helpers() {
    std::cout << "--- base64 encode/decode ---\n";
    std::string s = "Hello, World! This is a test.";
    auto encoded = detail::base64_encode(
        reinterpret_cast<const uint8_t *>(s.data()), s.size());
    auto decoded = detail::base64_decode(encoded);
    std::string back(decoded.begin(), decoded.end());
    require(back == s, "base64 roundtrip");
    require(!encoded.empty(), "encoded non-empty");

    // All zeros
    std::vector<uint8_t> zeros(16, 0);
    auto enc0 = detail::base64_encode(zeros.data(), zeros.size());
    auto dec0 = detail::base64_decode(enc0);
    require(dec0 == zeros, "zero bytes base64 roundtrip");
}

int main() {
    test_generate_key();
    test_key_base64_roundtrip();
    test_wrong_key_length();
    test_encrypt_decrypt_basic();
    test_empty_plaintext();
    test_unicode_plaintext();
    test_ciphertext_is_different_each_time();
    test_wrong_key_fails();
    test_tampered_ciphertext_fails();
    test_try_decrypt();
    test_key_rotation();
    test_large_plaintext();
    test_binary_data();
    test_base64_helpers();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
