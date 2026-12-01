#pragma once
// caramel/encryption/encrypter.hpp — AES-256-GCM authenticated encryption
//
// API surface:
//   Encrypter enc(key_32_bytes);
//   std::string cipher = enc.encrypt(plaintext);   // base64(iv + tag + ciphertext)
//   std::string plain  = enc.decrypt(cipher);      // throws on auth failure
//   bool        ok     = enc.try_decrypt(cipher, out);
//
//   Encrypter::generate_key()  — returns a random 32-byte key string
//   Encrypter::key_from_base64(b64)  — decode a base64-encoded key

#include <array>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace caramel {

// ---------------------------------------------------------------------------
// EncryptionException
// ---------------------------------------------------------------------------
class EncryptionException : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// Internal base64 helpers (no external dependency)
// ---------------------------------------------------------------------------
namespace detail {

inline std::string base64_encode(const uint8_t *data, size_t len) {
    static constexpr char t[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        out += t[(v >> 18) & 0x3F];
        out += t[(v >> 12) & 0x3F];
        out += (i + 1 < len) ? t[(v >> 6) & 0x3F] : '=';
        out += (i + 2 < len) ? t[(v     ) & 0x3F] : '=';
    }
    return out;
}

inline std::vector<uint8_t> base64_decode(const std::string &s) {
    static constexpr uint8_t T[256] = {
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255, 62,255,255,255, 63,
         52, 53, 54, 55, 56, 57, 58, 59, 60, 61,255,255,255,  0,255,255,
        255,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14,
         15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,255,255,255,255,255,
        255, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
         41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
        255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
    };
    std::vector<uint8_t> out;
    out.reserve((s.size() / 4) * 3);
    uint32_t v = 0; int bits = 0;
    for (unsigned char c : s) {
        if (c == '=') break;
        uint8_t d = T[c];
        if (d == 255) continue; // skip whitespace etc.
        v = (v << 6) | d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((v >> bits) & 0xFF));
        }
    }
    return out;
}

} // namespace detail

// ---------------------------------------------------------------------------
// Encrypter — AES-256-GCM
// Key must be exactly 32 bytes.
// Cipher wire format: base64( IV(12) || Tag(16) || Ciphertext )
// ---------------------------------------------------------------------------
class Encrypter {
    static constexpr int IV_LEN  = 12;
    static constexpr int TAG_LEN = 16;
    static constexpr int KEY_LEN = 32;

public:
    explicit Encrypter(std::string key) : key_(std::move(key)) {
        if (key_.size() != KEY_LEN)
            throw EncryptionException("Encrypter: key must be exactly 32 bytes");
    }

    // Generate a cryptographically random 32-byte key
    static std::string generate_key() {
        uint8_t buf[KEY_LEN];
        if (RAND_bytes(buf, KEY_LEN) != 1)
            throw EncryptionException("Encrypter: RAND_bytes failed");
        return std::string(reinterpret_cast<char *>(buf), KEY_LEN);
    }

    // Decode a base64-encoded key (e.g. from config)
    static std::string key_from_base64(const std::string &b64) {
        auto raw = detail::base64_decode(b64);
        return std::string(raw.begin(), raw.end());
    }

    // Encode the key to base64 (for storage in config)
    static std::string key_to_base64(const std::string &key) {
        return detail::base64_encode(
            reinterpret_cast<const uint8_t *>(key.data()), key.size());
    }

    // Encrypt plaintext; returns base64(IV || Tag || Ciphertext)
    std::string encrypt(const std::string &plaintext) const {
        // Generate random IV
        uint8_t iv[IV_LEN];
        if (RAND_bytes(iv, IV_LEN) != 1)
            throw EncryptionException("Encrypter::encrypt: RAND_bytes failed");

        // Allocate output buffer (same size as plaintext for GCM)
        std::vector<uint8_t> ciphertext(plaintext.size());
        uint8_t tag[TAG_LEN];

        EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
        if (!ctx) throw EncryptionException("Encrypter::encrypt: EVP_CIPHER_CTX_new failed");

        auto cleanup = [&] { EVP_CIPHER_CTX_free(ctx); };
        try {
            if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1)
                throw EncryptionException("Encrypter::encrypt: init failed");
            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, IV_LEN, nullptr) != 1)
                throw EncryptionException("Encrypter::encrypt: set IV len failed");
            if (EVP_EncryptInit_ex(ctx, nullptr, nullptr,
                                   reinterpret_cast<const uint8_t *>(key_.data()), iv) != 1)
                throw EncryptionException("Encrypter::encrypt: set key/iv failed");

            int out_len = 0;
            if (!plaintext.empty()) {
                if (EVP_EncryptUpdate(ctx, ciphertext.data(), &out_len,
                                      reinterpret_cast<const uint8_t *>(plaintext.data()),
                                      static_cast<int>(plaintext.size())) != 1)
                    throw EncryptionException("Encrypter::encrypt: EncryptUpdate failed");
            }

            int final_len = 0;
            if (EVP_EncryptFinal_ex(ctx, ciphertext.data() + out_len, &final_len) != 1)
                throw EncryptionException("Encrypter::encrypt: EncryptFinal failed");

            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, TAG_LEN, tag) != 1)
                throw EncryptionException("Encrypter::encrypt: get tag failed");
        } catch (...) { cleanup(); throw; }
        cleanup();

        // Wire: IV || Tag || Ciphertext
        std::vector<uint8_t> wire;
        wire.resize(IV_LEN + TAG_LEN + plaintext.size());
        std::memcpy(wire.data(), iv, IV_LEN);
        std::memcpy(wire.data() + IV_LEN, tag, TAG_LEN);
        if (!plaintext.empty())
            std::memcpy(wire.data() + IV_LEN + TAG_LEN, ciphertext.data(), plaintext.size());

        return detail::base64_encode(wire.data(), wire.size());
    }

    // Decrypt base64(IV || Tag || Ciphertext); throws on auth failure
    std::string decrypt(const std::string &cipherb64) const {
        auto wire = detail::base64_decode(cipherb64);
        if (wire.size() < IV_LEN + TAG_LEN)
            throw EncryptionException("Encrypter::decrypt: payload too short");

        const uint8_t *iv  = wire.data();
        uint8_t tag[TAG_LEN];
        std::memcpy(tag, wire.data() + IV_LEN, TAG_LEN);
        const uint8_t *ct  = wire.data() + IV_LEN + TAG_LEN;
        size_t ct_len = wire.size() - IV_LEN - TAG_LEN;

        std::vector<uint8_t> plain(ct_len);

        EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
        if (!ctx) throw EncryptionException("Encrypter::decrypt: EVP_CIPHER_CTX_new failed");

        auto cleanup = [&] { EVP_CIPHER_CTX_free(ctx); };
        try {
            if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1)
                throw EncryptionException("Encrypter::decrypt: init failed");
            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, IV_LEN, nullptr) != 1)
                throw EncryptionException("Encrypter::decrypt: set IV len failed");
            if (EVP_DecryptInit_ex(ctx, nullptr, nullptr,
                                   reinterpret_cast<const uint8_t *>(key_.data()), iv) != 1)
                throw EncryptionException("Encrypter::decrypt: set key/iv failed");

            int out_len = 0;
            if (ct_len > 0) {
                if (EVP_DecryptUpdate(ctx, plain.data(), &out_len, ct,
                                      static_cast<int>(ct_len)) != 1)
                    throw EncryptionException("Encrypter::decrypt: DecryptUpdate failed");
            }

            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, TAG_LEN, tag) != 1)
                throw EncryptionException("Encrypter::decrypt: set tag failed");

            int final_len = 0;
            int ret = EVP_DecryptFinal_ex(ctx, plain.data() + out_len, &final_len);
            if (ret <= 0)
                throw EncryptionException("Encrypter::decrypt: authentication failed");
        } catch (...) { cleanup(); throw; }
        cleanup();

        return std::string(plain.begin(), plain.end());
    }

    // Non-throwing decrypt; returns false on failure
    bool try_decrypt(const std::string &cipherb64, std::string &out) const noexcept {
        try {
            out = decrypt(cipherb64);
            return true;
        } catch (...) {
            return false;
        }
    }

    // Key rotation: re-encrypt under a new key
    std::string rotate(const std::string &cipherb64, const Encrypter &new_enc) const {
        return new_enc.encrypt(decrypt(cipherb64));
    }

private:
    std::string key_;
};

} // namespace caramel
