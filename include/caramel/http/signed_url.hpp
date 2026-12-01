#pragma once
// caramel/http/signed_url.hpp — Signed URL generation and verification.
//
// API:
//   SignedUrl::create(base_url, app_key)
//       → base_url + "?signature=<hmac>"
//   SignedUrl::create_temporary(base_url, expires_at, app_key)
//       → base_url + "?expires=<unix_ts>&signature=<hmac>"
//   SignedUrl::verify(full_url, app_key)
//       → true if signature is valid (and not expired)
//
// The signature is HMAC-SHA256 of the URL without the signature param,
// URL-safe base64 encoded (- instead of +, _ instead of /).
//
// Integrates with Application::signed_route() / temporary_signed_route().

#include <chrono>
#include <cstdint>
#include <ctime>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <openssl/evp.h>
#include <openssl/hmac.h>

namespace caramel {

class SignedUrlException : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

class SignedUrl {
  public:
    // ----- Generate a signed URL -------------------------------------------

    // Append a ?signature= query parameter to `base_url`.
    static std::string create(const std::string &base_url, const std::string &app_key) {
        std::string sep = base_url.find('?') == std::string::npos ? "?" : "&";
        std::string url_to_sign = base_url;
        std::string sig = hmac_b64(url_to_sign, app_key);
        return base_url + sep + "signature=" + url_encode(sig);
    }

    // Append ?expires=<unix_ts>&signature= to `base_url`.
    static std::string create_temporary(const std::string &base_url,
                                        std::time_t expires_at,
                                        const std::string &app_key) {
        std::string sep = base_url.find('?') == std::string::npos ? "?" : "&";
        std::string url_with_expiry =
            base_url + sep + "expires=" + std::to_string(expires_at);
        std::string sig = hmac_b64(url_with_expiry, app_key);
        return url_with_expiry + "&signature=" + url_encode(sig);
    }

    // Convenience: create_temporary from a duration.
    static std::string create_temporary(const std::string &base_url,
                                        std::chrono::seconds ttl,
                                        const std::string &app_key) {
        auto expires_at =
            static_cast<std::time_t>(std::time(nullptr) + ttl.count());
        return create_temporary(base_url, expires_at, app_key);
    }

    // ----- Verify a signed URL ---------------------------------------------

    // Returns true if the URL contains a valid, non-expired signature.
    static bool verify(const std::string &full_url, const std::string &app_key) {
        // Find and extract the signature param.
        auto [url_without_sig, sig] = extract_signature(full_url);
        if (sig.empty()) return false;

        // Check expiry if present.
        auto expires = extract_expires(url_without_sig);
        if (expires != 0) {
            if (std::time(nullptr) > expires) return false;
        }

        // Verify HMAC.
        std::string expected_sig = hmac_b64(url_without_sig, app_key);
        return constant_time_equal(url_decode(sig), expected_sig);
    }

  private:
    // HMAC-SHA256, base64url-encoded.
    static std::string hmac_b64(const std::string &data, const std::string &key) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digest_len = 0;
        HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
             reinterpret_cast<const unsigned char *>(data.data()),
             data.size(), digest, &digest_len);
        return base64url_encode(digest, digest_len);
    }

    static std::string base64url_encode(const uint8_t *data, size_t len) {
        static constexpr char t[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string out;
        out.reserve(((len + 2) / 3) * 4);
        for (size_t i = 0; i < len; i += 3) {
            uint32_t v = static_cast<uint32_t>(data[i]) << 16;
            if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
            if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
            out += t[(v >> 18) & 0x3F];
            out += t[(v >> 12) & 0x3F];
            out += (i + 1 < len) ? t[(v >> 6) & 0x3F] : '=';
            out += (i + 2 < len) ? t[(v     ) & 0x3F] : '=';
        }
        return out;
    }

    // URL percent-encode a base64url string (only '=' needs encoding → %3D).
    static std::string url_encode(const std::string &s) {
        std::string out;
        out.reserve(s.size());
        for (unsigned char c : s) {
            if (c == '=') out += "%3D";
            else out += static_cast<char>(c);
        }
        return out;
    }

    // Reverse url_encode.
    static std::string url_decode(const std::string &s) {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                // decode hex pair
                auto hex_val = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return 0;
                };
                out += static_cast<char>((hex_val(s[i+1]) << 4) | hex_val(s[i+2]));
                i += 2;
            } else {
                out += s[i];
            }
        }
        return out;
    }

    // Extract the signature param value and return {url_without_sig, sig_value}.
    static std::pair<std::string, std::string> extract_signature(const std::string &url) {
        // Find "signature=" (and strip it plus preceding & or ?)
        auto sig_pos = url.find("signature=");
        if (sig_pos == std::string::npos) return {url, ""};

        // Extract value until next & or end.
        size_t val_start = sig_pos + 10; // len("signature=")
        size_t val_end = url.find('&', val_start);
        std::string sig_val = (val_end == std::string::npos)
                            ? url.substr(val_start)
                            : url.substr(val_start, val_end - val_start);

        // Remove the signature param (and trailing/leading & or ?)
        std::string without_sig = url.substr(0, sig_pos);
        if (!without_sig.empty() && (without_sig.back() == '&' || without_sig.back() == '?'))
            without_sig.pop_back();
        if (val_end != std::string::npos) {
            // There are params after signature.
            std::string rest = url.substr(val_end + 1);
            if (!without_sig.empty()) without_sig += '&';
            without_sig += rest;
        }
        return {without_sig, sig_val};
    }

    // Extract the ?expires= value (0 if not present).
    static std::time_t extract_expires(const std::string &url) {
        auto pos = url.find("expires=");
        if (pos == std::string::npos) return 0;
        pos += 8; // len("expires=")
        auto end = url.find('&', pos);
        std::string val = (end == std::string::npos) ? url.substr(pos)
                                                     : url.substr(pos, end - pos);
        try { return static_cast<std::time_t>(std::stoll(val)); }
        catch (...) { return 0; }
    }

    // Constant-time string comparison.
    static bool constant_time_equal(const std::string &a, const std::string &b) {
        if (a.size() != b.size()) return false;
        volatile unsigned char diff = 0;
        for (size_t i = 0; i < a.size(); ++i)
            diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
        return diff == 0;
    }
};

} // namespace caramel
