#pragma once
// caramel/cookie/cookie.hpp
// Laravel-compatible cookie value objects and a CookieJar (request/response).
//
// Features:
//   - Cookie value type with all standard attributes (Secure, HttpOnly,
//     SameSite, Path, Domain, MaxAge/Expires)
//   - HMAC-SHA256 signing for tamper detection (opt-in, requires a secret key)
//   - CookieJar: parse request Cookie header, queue response cookies
//   - queue() / forget() idiom matching Laravel's Cookie facade
//
// Security note: signing provides integrity, NOT confidentiality.
// For sensitive values use Encryption on top.

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <chrono>
#include <cstring>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// SameSite attribute
// ---------------------------------------------------------------------------
enum class SameSite { Lax, Strict, None };

// ---------------------------------------------------------------------------
// Cookie — immutable value object
// ---------------------------------------------------------------------------
struct Cookie {
    std::string name;
    std::string value;
    std::optional<int64_t>    max_age;   // seconds; 0 → delete
    std::optional<std::string> expires;  // RFC 1123 date string
    std::string path     = "/";
    std::string domain   = "";
    bool        secure   = false;
    bool        http_only = true;
    SameSite    same_site = SameSite::Lax;

    // Build the Set-Cookie header string
    std::string to_header() const {
        std::ostringstream o;
        o << name << "=" << value;
        if (!path.empty()) o << "; Path=" << path;
        if (!domain.empty()) o << "; Domain=" << domain;
        if (max_age.has_value()) o << "; Max-Age=" << *max_age;
        if (expires.has_value()) o << "; Expires=" << *expires;
        if (secure) o << "; Secure";
        if (http_only) o << "; HttpOnly";
        switch (same_site) {
            case SameSite::Strict: o << "; SameSite=Strict"; break;
            case SameSite::None:   o << "; SameSite=None";   break;
            default:               o << "; SameSite=Lax";    break;
        }
        return o.str();
    }
};

// ---------------------------------------------------------------------------
// Cookie signing via HMAC-SHA256
// ---------------------------------------------------------------------------
namespace detail {

inline std::string hex_encode(const unsigned char *data, unsigned int len) {
    static const char HEX[] = "0123456789abcdef";
    std::string out(len * 2, '\0');
    for (unsigned int i = 0; i < len; ++i) {
        out[2 * i]     = HEX[data[i] >> 4];
        out[2 * i + 1] = HEX[data[i] & 0xf];
    }
    return out;
}

inline std::string hmac_sha256(std::string_view key, std::string_view data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int  dlen = 0;
    HMAC(EVP_sha256(),
         key.data(),  static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char *>(data.data()),
         static_cast<int>(data.size()),
         digest, &dlen);
    return hex_encode(digest, dlen);
}

// Constant-time string comparison
inline bool secure_eq(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    int diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    return diff == 0;
}

} // namespace detail

// ---------------------------------------------------------------------------
// CookieSigner — sign/verify cookie values
// ---------------------------------------------------------------------------
class CookieSigner {
public:
    static constexpr std::string_view PREFIX = "s:";

    explicit CookieSigner(std::string key) : key_(std::move(key)) {}

    // Returns "s:<value>.<hmac>"
    std::string sign(const std::string &name, const std::string &value) const {
        std::string mac = detail::hmac_sha256(key_, name + ":" + value);
        return std::string(PREFIX) + value + "." + mac;
    }

    // Returns the original value if signature is valid, nullopt otherwise.
    std::optional<std::string> verify(const std::string &name,
                                       const std::string &signed_value) const {
        if (!signed_value.starts_with(PREFIX)) return std::nullopt;
        std::string inner = signed_value.substr(PREFIX.size());
        auto dot = inner.rfind('.');
        if (dot == std::string::npos) return std::nullopt;
        std::string val = inner.substr(0, dot);
        std::string mac = inner.substr(dot + 1);
        std::string expected = detail::hmac_sha256(key_, name + ":" + val);
        if (!detail::secure_eq(mac, expected)) return std::nullopt;
        return val;
    }

private:
    std::string key_;
};

// ---------------------------------------------------------------------------
// CookieJar — parses incoming cookies; queues outgoing cookies
// ---------------------------------------------------------------------------
class CookieJar {
public:
    CookieJar() = default;
    explicit CookieJar(std::optional<std::string> signing_key)
        : signer_(signing_key
                      ? std::optional<CookieSigner>(*signing_key)
                      : std::nullopt) {}

    // ----- incoming (request) -----

    // Parse a Cookie: header value (name=value; name2=value2 ...)
    void parse(const std::string &header) {
        incoming_.clear();
        std::string_view s(header);
        while (!s.empty()) {
            auto semi = s.find(';');
            auto pair = (semi == std::string_view::npos) ? s : s.substr(0, semi);
            if (semi != std::string_view::npos)
                s = s.substr(semi + 1);
            else
                s = {};
            // trim leading space
            while (!pair.empty() && pair.front() == ' ') pair.remove_prefix(1);
            auto eq = pair.find('=');
            if (eq == std::string_view::npos) continue;
            std::string name(pair.substr(0, eq));
            std::string val(pair.substr(eq + 1));
            incoming_[name] = val;
        }
    }

    // Raw value from request (no signature verification)
    std::optional<std::string> get_raw(const std::string &name) const {
        auto it = incoming_.find(name);
        if (it == incoming_.end()) return std::nullopt;
        return it->second;
    }

    // Value from request; if signer configured, verify signature automatically
    std::optional<std::string> get(const std::string &name) const {
        auto raw = get_raw(name);
        if (!raw) return std::nullopt;
        if (signer_) return signer_->verify(name, *raw);
        return raw;
    }

    bool has(const std::string &name) const {
        return incoming_.count(name) > 0;
    }

    // ----- outgoing (response) -----

    // Queue a cookie to be sent; signs value if signer is configured
    void queue(Cookie c) {
        if (signer_)
            c.value = signer_->sign(c.name, c.value);
        queued_.push_back(std::move(c));
    }

    // Queue a deletion cookie (Max-Age=0)
    void forget(const std::string &name,
                const std::string &path   = "/",
                const std::string &domain = "") {
        Cookie c;
        c.name    = name;
        c.value   = "";
        c.max_age = 0;
        c.path    = path;
        c.domain  = domain;
        queued_.push_back(std::move(c));
    }

    const std::vector<Cookie> &queued() const { return queued_; }

    // Collect Set-Cookie headers for all queued cookies
    std::vector<std::string> response_headers() const {
        std::vector<std::string> hdrs;
        for (const auto &c : queued_)
            hdrs.push_back(c.to_header());
        return hdrs;
    }

private:
    std::unordered_map<std::string, std::string> incoming_;
    std::vector<Cookie> queued_;
    std::optional<CookieSigner> signer_;
};

} // namespace caramel
