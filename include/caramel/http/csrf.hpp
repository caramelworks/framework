#pragma once
/// caramel/http/csrf.hpp — CSRF protection middleware using double-submit cookie.
///
/// Usage (in app bootstrap, typically before route handlers):
///   auto csrf = caramel::http::Csrf::make("your-32-byte-secret-key!!");
///   app.use(csrf);
///
/// How it works (double-submit cookie pattern):
///   1. On every request, the middleware looks for a cookie named "_caramel_token".
///   2. If absent, a new random nonce is generated and stored in the cookie.
///   3. For state-changing methods (POST, PUT, PATCH, DELETE), the middleware
///      checks that the request includes a matching token in:
///        - The "_token" form field (URL-encoded body), OR
///        - The "X-CSRF-Token" or "X-XSRF-Token" request header.
///   4. The token is a hex-encoded HMAC-SHA256 of the nonce with the app secret.
///      Validation recomputes the HMAC and compares securely.
///   5. On mismatch: returns HTTP 419 (Page Expired).
///
/// In templates, inject the token with:
///   <input type="hidden" name="_token" value="{{ csrf_token }}">
/// Or access it programmatically via caramel::http::Csrf::token_for(request).
#include <caramel/http.hpp>
#include <caramel/support/str.hpp>
#include <array>
#include <cstring>
#include <iomanip>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <sstream>
#include <string>

namespace caramel::http {

class Csrf {
  public:
    static constexpr const char *COOKIE_NAME  = "_caramel_token";
    static constexpr const char *FIELD_NAME   = "_token";
    static constexpr int         NONCE_BYTES  = 16; // 32-char hex nonce

    /// Create a CSRF middleware with the given secret (at least 16 bytes recommended).
    static Csrf make(std::string secret) {
        Csrf c;
        c.secret_ = std::move(secret);
        return c;
    }

    /// Middleware handler.
    Response operator()(const Request &req, const Application::Next &next) const {
        // 1. Retrieve or generate the nonce from the cookie.
        const std::string cookie_header = req.header("cookie");
        std::string nonce = extract_cookie(cookie_header, COOKIE_NAME);
        bool fresh = false;
        if (nonce.empty()) {
            nonce = random_nonce();
            fresh = true;
        }

        // 2. For state-changing methods, validate the submitted token.
        const std::string &method = req.method;
        const bool needs_check = method == "POST" || method == "PUT" ||
                                 method == "PATCH" || method == "DELETE";
        if (needs_check) {
            const std::string submitted = extract_token(req);
            const std::string expected  = compute_token(nonce);
            if (submitted.empty() || !secure_compare(submitted, expected)) {
                Response r = Response::json(
                    R"({"message":"CSRF token mismatch."})", 419);
                r.headers["Content-Type"] = "application/json";
                return r;
            }
        }

        // 3. Continue to the next middleware / handler.
        Response resp = next();

        // 4. Set/refresh the cookie on the response.
        if (fresh || needs_check) {
            // Regenerate nonce after a valid state-changing request.
            const std::string new_nonce = fresh ? nonce : random_nonce();
            resp.headers["Set-Cookie"] =
                std::string(COOKIE_NAME) + "=" + new_nonce +
                "; Path=/; HttpOnly; SameSite=Strict";
        }
        return resp;
    }

    /// Return the CSRF token for the given nonce (or for the nonce in the request cookie).
    std::string token_for(const Request &req) const {
        const std::string nonce = extract_cookie(req.header("cookie"), COOKIE_NAME);
        if (nonce.empty()) return "";
        return compute_token(nonce);
    }

  private:
    std::string secret_;

    static std::string random_nonce() {
        unsigned char buf[NONCE_BYTES];
        RAND_bytes(buf, NONCE_BYTES);
        std::ostringstream oss;
        for (int i = 0; i < NONCE_BYTES; ++i)
            oss << std::hex << std::setw(2) << std::setfill('0')
                << static_cast<int>(buf[i]);
        return oss.str();
    }

    std::string compute_token(const std::string &nonce) const {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int len = 0;
        HMAC(EVP_sha256(),
             secret_.data(), static_cast<int>(secret_.size()),
             reinterpret_cast<const unsigned char *>(nonce.data()),
             nonce.size(), digest, &len);
        std::ostringstream oss;
        for (unsigned int i = 0; i < len; ++i)
            oss << std::hex << std::setw(2) << std::setfill('0')
                << static_cast<int>(digest[i]);
        return oss.str();
    }

    // Extract the value of a named cookie from a "Cookie: a=b; c=d" header.
    static std::string extract_cookie(const std::string &header, const char *name) {
        const std::string prefix = std::string(name) + "=";
        std::size_t pos = 0;
        while (pos < header.size()) {
            // Skip whitespace.
            while (pos < header.size() && header[pos] == ' ') ++pos;
            if (header.substr(pos, prefix.size()) == prefix) {
                const auto start = pos + prefix.size();
                const auto end   = header.find(';', start);
                return end == std::string::npos ? header.substr(start)
                                               : header.substr(start, end - start);
            }
            pos = header.find(';', pos);
            if (pos == std::string::npos) break;
            ++pos;
        }
        return {};
    }

    // Extract CSRF token from the request (_token field, X-CSRF-Token, or X-XSRF-Token header).
    static std::string extract_token(const Request &req) {
        // 1. X-CSRF-Token header.
        auto t = req.header("x-csrf-token");
        if (!t.empty()) return t;
        // 2. X-XSRF-Token header.
        t = req.header("x-xsrf-token");
        if (!t.empty()) return t;
        // 3. _token field in URL-encoded body.
        const std::string &body = req.body;
        const std::string field = "_token=";
        const auto pos = body.find(field);
        if (pos != std::string::npos) {
            const auto start = pos + field.size();
            const auto end   = body.find('&', start);
            const std::string raw = end == std::string::npos
                ? body.substr(start) : body.substr(start, end - start);
            return url_decode(raw);
        }
        return {};
    }

    // Constant-time string comparison.
    static bool secure_compare(const std::string &a, const std::string &b) {
        if (a.size() != b.size()) return false;
        volatile unsigned char diff = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
        return diff == 0;
    }

    // Minimal URL-decode for the _token field.
    static std::string url_decode(const std::string &s) {
        std::string out;
        out.reserve(s.size());
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '+') {
                out += ' ';
            } else if (s[i] == '%' && i + 2 < s.size()) {
                const char hi = s[i + 1], lo = s[i + 2];
                auto hex = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    return -1;
                };
                const int h = hex(hi), l = hex(lo);
                if (h >= 0 && l >= 0) {
                    out += static_cast<char>((h << 4) | l);
                    i += 2;
                } else {
                    out += s[i];
                }
            } else {
                out += s[i];
            }
        }
        return out;
    }
};

} // namespace caramel::http
