#pragma once
// caramel/hashing/hash.hpp — PBKDF2-SHA256 password hashing via OpenSSL
// Format: $pbkdf2-sha256$<iterations>$<b64salt>$<b64key>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace caramel {

class HashException : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct HashInfo {
    std::string algorithm;   // "pbkdf2-sha256"
    int         iterations;
};

class Hash {
public:
    // ---- tuneable defaults ------------------------------------------------
    static inline int default_iterations = 600'000;  // OWASP 2023 minimum
    static constexpr int salt_bytes      = 16;
    static constexpr int key_bytes       = 32;

    // -----------------------------------------------------------------------
    // make() — hash a plain password; returns a portable encoded string
    static std::string make(std::string_view password,
                            int iterations = default_iterations) {
        std::vector<uint8_t> salt(salt_bytes);
        if (RAND_bytes(salt.data(), salt_bytes) != 1)
            throw HashException("RAND_bytes failed");

        std::vector<uint8_t> key(key_bytes);
        if (PKCS5_PBKDF2_HMAC(
                password.data(), static_cast<int>(password.size()),
                salt.data(), salt_bytes,
                iterations, EVP_sha256(),
                key_bytes, key.data()) != 1)
            throw HashException("PKCS5_PBKDF2_HMAC failed");

        return encode(iterations, salt, key);
    }

    // check() — verify a plain password against a stored hash
    static bool check(std::string_view password, const std::string &stored) {
        auto [iters, salt, expected] = decode(stored);

        std::vector<uint8_t> derived(key_bytes);
        if (PKCS5_PBKDF2_HMAC(
                password.data(), static_cast<int>(password.size()),
                salt.data(), static_cast<int>(salt.size()),
                iters, EVP_sha256(),
                key_bytes, derived.data()) != 1)
            throw HashException("PKCS5_PBKDF2_HMAC failed");

        if (derived.size() != expected.size())
            return false;
        // constant-time compare
        return CRYPTO_memcmp(derived.data(), expected.data(), derived.size()) == 0;
    }

    // needs_rehash() — returns true if the stored hash uses different params
    static bool needs_rehash(const std::string &stored,
                             int target = default_iterations) noexcept {
        try {
            auto [iters, salt, key] = decode(stored);
            return iters != target;
        } catch (...) {
            return true;
        }
    }

    // info() — return metadata about a stored hash
    static HashInfo info(const std::string &stored) {
        auto [iters, salt, key] = decode(stored);
        return HashInfo{"pbkdf2-sha256", iters};
    }

private:
    // ---- base64 (standard alphabet with padding) --------------------------
    static constexpr std::string_view B64 =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    static std::string b64_encode(const std::vector<uint8_t> &data) {
        std::string out;
        out.reserve(((data.size() + 2) / 3) * 4);
        size_t i = 0;
        for (; i + 2 < data.size(); i += 3) {
            uint32_t v = (uint32_t(data[i]) << 16)
                       | (uint32_t(data[i+1]) << 8)
                       |  uint32_t(data[i+2]);
            out += B64[(v >> 18) & 0x3F];
            out += B64[(v >> 12) & 0x3F];
            out += B64[(v >>  6) & 0x3F];
            out += B64[(v      ) & 0x3F];
        }
        if (i + 1 == data.size()) {
            uint32_t v = uint32_t(data[i]) << 16;
            out += B64[(v >> 18) & 0x3F];
            out += B64[(v >> 12) & 0x3F];
            out += '='; out += '=';
        } else if (i + 2 == data.size()) {
            uint32_t v = (uint32_t(data[i]) << 16) | (uint32_t(data[i+1]) << 8);
            out += B64[(v >> 18) & 0x3F];
            out += B64[(v >> 12) & 0x3F];
            out += B64[(v >>  6) & 0x3F];
            out += '=';
        }
        return out;
    }

    static std::vector<uint8_t> b64_decode(const std::string &s) {
        // Build reverse table
        std::array<int8_t, 256> rev;
        rev.fill(-1);
        for (int i = 0; i < 64; ++i)
            rev[static_cast<uint8_t>(B64[i])] = static_cast<int8_t>(i);

        std::vector<uint8_t> out;
        out.reserve(s.size() * 3 / 4);
        uint32_t acc = 0;
        int bits = 0;
        for (unsigned char c : s) {
            if (c == '=') break;
            int8_t v = rev[c];
            if (v < 0) throw HashException("invalid base64 character");
            acc = (acc << 6) | uint32_t(v);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                out.push_back(uint8_t(acc >> bits));
                acc &= (1u << bits) - 1;
            }
        }
        return out;
    }

    // ---- encoded string format: $pbkdf2-sha256$<iters>$<b64salt>$<b64key> -
    static std::string encode(int iters,
                              const std::vector<uint8_t> &salt,
                              const std::vector<uint8_t> &key) {
        return "$pbkdf2-sha256$" + std::to_string(iters)
             + "$" + b64_encode(salt)
             + "$" + b64_encode(key);
    }

    static std::tuple<int, std::vector<uint8_t>, std::vector<uint8_t>>
    decode(const std::string &stored) {
        // expected: $pbkdf2-sha256$<iters>$<b64salt>$<b64key>
        if (!stored.starts_with("$pbkdf2-sha256$"))
            throw HashException("unsupported hash format");

        auto after_algo = stored.find('$', 15); // skip leading $pbkdf2-sha256$
        if (after_algo == std::string::npos)
            throw HashException("malformed hash: missing iterations");

        // parse iterations
        size_t iters_start = 15;
        size_t dollar2 = stored.find('$', iters_start);
        if (dollar2 == std::string::npos)
            throw HashException("malformed hash: missing salt");
        int iters = std::stoi(stored.substr(iters_start, dollar2 - iters_start));

        size_t salt_start = dollar2 + 1;
        size_t dollar3 = stored.find('$', salt_start);
        if (dollar3 == std::string::npos)
            throw HashException("malformed hash: missing key");

        auto salt = b64_decode(stored.substr(salt_start, dollar3 - salt_start));
        auto key  = b64_decode(stored.substr(dollar3 + 1));

        return {iters, std::move(salt), std::move(key)};
    }
};

} // namespace caramel
