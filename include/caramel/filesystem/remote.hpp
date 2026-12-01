// caramel/filesystem/remote.hpp — Remote storage driver for S3-compatible APIs
//
// Provides RemoteDisk with the same API as LocalDisk:
//   put(path, content), get(path), exists(path), delete_(path),
//   files(dir), url(path)
//
// Backends:
//   - HttpRemoteDisk: plain HTTP/HTTPS REST (PUT /path, GET /path, DELETE /path)
//     Compatible with MinIO, S3-compatible APIs and simple HTTP file servers.
//   - S3Disk: AWS S3 with Signature Version 4 signing (requires OpenSSL).
//
// Registration with StorageManager (see filesystem/storage.hpp):
//   manager.add_remote_disk("s3", S3Config{...});
//   manager.add_remote_disk("minio", HttpRemoteConfig{"http://minio:9000/bucket"});
//
// Tests run against Http::fake() — no real server required.
#pragma once
#include <caramel/filesystem/storage.hpp>
#include <caramel/http_client.hpp>
#include <caramel/support/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

// OpenSSL HMAC for S3 Signature V4
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>

namespace caramel {

// ===========================================================================
// HttpRemoteConfig — simple HTTP/REST remote storage
// ===========================================================================
struct HttpRemoteConfig {
    std::string base_url;    // e.g. "http://minio:9000/bucket"
    std::string url_prefix;  // public URL prefix for url() helper
    std::map<std::string, std::string> headers; // e.g. {"Authorization": "Bearer token"}
};

// ===========================================================================
// HttpRemoteDisk — plain HTTP REST storage (MinIO, WebDAV-lite, etc.)
// ===========================================================================
class HttpRemoteDisk {
public:
    explicit HttpRemoteDisk(HttpRemoteConfig config)
        : cfg_(std::move(config)) {
        while (!cfg_.base_url.empty() && cfg_.base_url.back() == '/')
            cfg_.base_url.pop_back();
    }

    std::string url(const std::string &path) const {
        return cfg_.url_prefix.empty() ? cfg_.base_url + "/" + path
                                       : cfg_.url_prefix + "/" + path;
    }

    bool put(const std::string &path, const std::string &content) {
        auto res = build_request().put(endpoint(path), content);
        return res.ok();
    }

    std::optional<std::string> get(const std::string &path) {
        auto res = build_request().get(endpoint(path));
        if (!res.ok()) return std::nullopt;
        return res.body();
    }

    bool exists(const std::string &path) {
        // HEAD or GET; Http client may not have HEAD, use GET
        auto res = build_request().get(endpoint(path));
        return res.ok();
    }

    bool delete_(const std::string &path) {
        auto res = build_request().delete_(endpoint(path));
        return res.ok();
    }

    // List files with the given prefix by calling GET /?prefix=<dir>
    // The response is assumed to be a JSON array of key strings (MinIO-compatible).
    std::vector<std::string> files(const std::string &directory = "") {
        std::string prefix = directory.empty() ? "" : directory + "/";
        auto res = build_request().get(cfg_.base_url + "/?prefix=" + prefix);
        if (!res.ok()) return {};
        // Parse JSON array of strings
        try {
            auto j = json::parse(res.body());
            std::vector<std::string> result;
            for (const auto &v : j.as_array())
                if (v.is_string()) result.push_back(v.as_string());
            return result;
        } catch (...) {
            return {};
        }
    }

private:
    HttpRemoteConfig cfg_;

    std::string endpoint(const std::string &path) const {
        return cfg_.base_url + "/" + path;
    }

    PendingRequest build_request() const {
        PendingRequest req;
        for (const auto &[k, v] : cfg_.headers)
            req.with_header(k, v);
        return req;
    }
};

// ===========================================================================
// S3Config — AWS S3-compatible configuration
// ===========================================================================
struct S3Config {
    std::string endpoint;        // e.g. "s3.amazonaws.com" or "minio:9000"
    std::string bucket;
    std::string region;          // e.g. "us-east-1"
    std::string access_key;
    std::string secret_key;
    bool        https = true;
};

// ===========================================================================
// S3Disk — AWS Signature V4 signed requests
// ===========================================================================
namespace detail {

// Hex-encode bytes
inline std::string hex(const uint8_t *data, std::size_t len) {
    std::string out(len * 2, '0');
    static const char *hex_chars = "0123456789abcdef";
    for (std::size_t i = 0; i < len; ++i) {
        out[i * 2]     = hex_chars[data[i] >> 4];
        out[i * 2 + 1] = hex_chars[data[i] & 0xF];
    }
    return out;
}

// SHA-256 digest
inline std::string sha256(const std::string &data) {
    uint8_t hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const uint8_t *>(data.data()), data.size(), hash);
    return hex(hash, SHA256_DIGEST_LENGTH);
}

// HMAC-SHA256
inline std::string hmac_sha256(const std::string &key, const std::string &msg) {
    uint8_t out[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    HMAC(EVP_sha256(),
         key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const uint8_t *>(msg.data()), msg.size(),
         out, &len);
    return std::string(reinterpret_cast<char *>(out), len);
}

// HMAC-SHA256 hex
inline std::string hmac_sha256_hex(const std::string &key, const std::string &msg) {
    uint8_t out[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    HMAC(EVP_sha256(),
         key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const uint8_t *>(msg.data()), msg.size(),
         out, &len);
    return hex(out, len);
}

// AWS date formatting
inline std::string utc_date_compact() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[9];
    std::strftime(buf, sizeof(buf), "%Y%m%d", &tm);
    return buf;
}

inline std::string utc_datetime_compact() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[17];
    std::strftime(buf, sizeof(buf), "%Y%m%dT%H%M%SZ", &tm);
    return buf;
}

} // namespace detail

class S3Disk {
public:
    explicit S3Disk(S3Config config) : cfg_(std::move(config)) {}

    std::string url(const std::string &path) const {
        std::string scheme = cfg_.https ? "https" : "http";
        return scheme + "://" + cfg_.endpoint + "/" + cfg_.bucket + "/" + path;
    }

    bool put(const std::string &path, const std::string &content) {
        return signed_request("PUT", path, content, "text/plain").ok();
    }

    std::optional<std::string> get(const std::string &path) {
        auto res = signed_request("GET", path, "", "");
        if (!res.ok()) return std::nullopt;
        return res.body();
    }

    bool exists(const std::string &path) {
        return signed_request("HEAD", path, "", "").ok();
    }

    bool delete_(const std::string &path) {
        return signed_request("DELETE", path, "", "").ok();
    }

    std::vector<std::string> files(const std::string &directory = "") {
        std::string prefix = directory.empty() ? "" : directory + "/";
        auto res = signed_request("GET", "", "", "", "?list-type=2&prefix=" + prefix);
        if (!res.ok()) return {};
        // Simple XML parse: extract <Key> elements
        const auto &body = res.body();
        std::vector<std::string> result;
        std::size_t pos = 0;
        while ((pos = body.find("<Key>", pos)) != std::string::npos) {
            pos += 5;
            auto end = body.find("</Key>", pos);
            if (end == std::string::npos) break;
            result.push_back(body.substr(pos, end - pos));
            pos = end + 6;
        }
        return result;
    }

private:
    S3Config cfg_;

    HttpResponse signed_request(const std::string &method,
                                 const std::string &path,
                                 const std::string &body,
                                 const std::string &content_type,
                                 const std::string &query = "") {
        // AWS Signature Version 4
        std::string date     = detail::utc_date_compact();
        std::string datetime = detail::utc_datetime_compact();
        std::string key_path = "/" + cfg_.bucket + "/" + path;
        std::string host     = cfg_.endpoint;
        std::string payload_hash = detail::sha256(body);

        // Canonical headers (must be sorted)
        std::string canonical_headers =
            "content-type:" + content_type + "\n"
            "host:" + host + "\n"
            "x-amz-content-sha256:" + payload_hash + "\n"
            "x-amz-date:" + datetime + "\n";
        std::string signed_headers = "content-type;host;x-amz-content-sha256;x-amz-date";

        // Canonical request
        std::string canonical_request =
            method + "\n"
            + key_path + "\n"
            + (query.empty() ? "" : query.substr(1)) + "\n"  // remove leading '?'
            + canonical_headers + "\n"
            + signed_headers + "\n"
            + payload_hash;

        // String to sign
        std::string credential_scope = date + "/" + cfg_.region + "/s3/aws4_request";
        std::string string_to_sign =
            "AWS4-HMAC-SHA256\n"
            + datetime + "\n"
            + credential_scope + "\n"
            + detail::sha256(canonical_request);

        // Signing key
        std::string sign_key = detail::hmac_sha256(
            detail::hmac_sha256(
                detail::hmac_sha256(
                    detail::hmac_sha256("AWS4" + cfg_.secret_key, date),
                    cfg_.region),
                "s3"),
            "aws4_request");

        std::string signature = detail::hmac_sha256_hex(sign_key, string_to_sign);

        std::string auth_header =
            "AWS4-HMAC-SHA256 Credential=" + cfg_.access_key + "/" + credential_scope +
            ", SignedHeaders=" + signed_headers +
            ", Signature=" + signature;

        std::string scheme = cfg_.https ? "https" : "http";
        std::string full_url = scheme + "://" + host + key_path + query;

        auto req = Http::with_headers({
            {"Authorization",        auth_header},
            {"Content-Type",         content_type},
            {"Host",                 host},
            {"x-amz-content-sha256", payload_hash},
            {"x-amz-date",           datetime},
        });

        if (method == "GET")    return req.get(full_url);
        if (method == "PUT")    return req.put(full_url, body);
        if (method == "DELETE") return req.delete_(full_url);
        // HEAD — not in Http API, use GET for compatibility
        return req.get(full_url);
    }
};

// ===========================================================================
// StorageManager extension: add_remote_disk overloads
// ===========================================================================
// Extend StorageManager with remote disk support via variant storage.
// Declared separately to avoid modifying the base storage.hpp.

class RemoteStorageManager {
public:
    // Local disks
    void add_disk(const std::string &name, fs::path root,
                  const std::string &url_prefix = "/storage") {
        local_disks_.emplace(name, LocalDisk{std::move(root), url_prefix});
    }
    // HTTP remote
    void add_remote_disk(const std::string &name, HttpRemoteConfig cfg) {
        http_disks_.emplace(name, HttpRemoteDisk{std::move(cfg)});
    }
    // S3 remote
    void add_remote_disk(const std::string &name, S3Config cfg) {
        s3_disks_.emplace(name, S3Disk{std::move(cfg)});
    }

    LocalDisk &disk(const std::string &name = "local") {
        auto it = local_disks_.find(name);
        if (it != local_disks_.end()) return it->second;
        throw StorageException("Unknown disk: " + name);
    }

    HttpRemoteDisk &http_disk(const std::string &name) {
        auto it = http_disks_.find(name);
        if (it != http_disks_.end()) return it->second;
        throw StorageException("Unknown HTTP remote disk: " + name);
    }

    S3Disk &s3_disk(const std::string &name) {
        auto it = s3_disks_.find(name);
        if (it != s3_disks_.end()) return it->second;
        throw StorageException("Unknown S3 disk: " + name);
    }

private:
    std::unordered_map<std::string, LocalDisk>       local_disks_;
    std::unordered_map<std::string, HttpRemoteDisk>  http_disks_;
    std::unordered_map<std::string, S3Disk>          s3_disks_;
};

} // namespace caramel
