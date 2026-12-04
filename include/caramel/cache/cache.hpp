#pragma once
// caramel/cache/cache.hpp — Laravel-like cache with array and file drivers
//
// API surface:
//   Cache::put(key, value, ttl_seconds)  — store (ttl=0 means forever)
//   Cache::get(key)                       — get optional<string>
//   Cache::get(key, default)              — get with fallback
//   Cache::has(key)                       — bool
//   Cache::forget(key)                    — bool
//   Cache::flush()                        — clear all
//   Cache::remember(key, ttl, fn)         — get-or-compute
//   Cache::forever(key, value)            — no expiry
//   Cache::increment/decrement(key, by)   — atomic integer ops
//   Cache::lock(name, ttl)               — returns AtomicLock

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#if __has_include(<openssl/rand.h>)
#  include <openssl/rand.h>
#endif

namespace caramel {

class CacheException : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// CacheEntry — value + optional expiry (epoch seconds, 0 = no expiry)
// ---------------------------------------------------------------------------
struct CacheEntry {
    std::string value;
    int64_t     expires_at = 0;  // Unix epoch seconds; 0 = never

    bool expired(int64_t now) const {
        return expires_at != 0 && now > expires_at;
    }
};

// ---------------------------------------------------------------------------
// CacheDriver interface
// ---------------------------------------------------------------------------
struct CacheDriver {
    virtual ~CacheDriver() = default;
    virtual bool        put(const std::string &key, const std::string &value, int64_t ttl) = 0;
    virtual std::optional<std::string> get(const std::string &key) = 0;
    virtual bool        has(const std::string &key) = 0;
    virtual bool        forget(const std::string &key) = 0;
    virtual void        flush() = 0;
    virtual bool        increment(const std::string &key, int64_t by, int64_t &result) = 0;
    virtual bool        decrement(const std::string &key, int64_t by, int64_t &result) = 0;
};

// ---------------------------------------------------------------------------
// AtomicLock — advisory named lock backed by the cache
// ---------------------------------------------------------------------------
class AtomicLock {
public:
    AtomicLock(CacheDriver &driver, std::string name, int64_t ttl, std::string owner)
        : driver_(driver), name_("lock:" + std::move(name)),
          ttl_(ttl), owner_(std::move(owner)) {}

    // Acquire the lock; returns true on success.
    bool acquire() {
        if (driver_.has(name_)) return false;
        return driver_.put(name_, owner_, ttl_);
    }

    // Release; only succeeds if this instance owns the lock.
    bool release() {
        auto stored = driver_.get(name_);
        if (!stored || *stored != owner_) return false;
        return driver_.forget(name_);
    }

    // Force-release regardless of owner.
    void force_release() { driver_.forget(name_); }

    // Returns true if the lock is currently held (by anyone).
    bool is_locked() { return driver_.has(name_); }

    // Block until the lock is acquired or timeout expires.
    // Returns true if acquired.
    bool block(std::chrono::milliseconds timeout = std::chrono::seconds(10),
               std::chrono::milliseconds poll    = std::chrono::milliseconds(50)) {
        auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            if (acquire()) return true;
            std::this_thread::sleep_for(poll);
        }
        return false;
    }

    const std::string &owner() const { return owner_; }
    const std::string &name() const { return name_; }

private:
    CacheDriver &driver_;
    std::string  name_;
    int64_t      ttl_;
    std::string  owner_;
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
namespace detail {
inline int64_t cache_now() {
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

inline std::string cache_encode_entry(const CacheEntry &e) {
    // Format: <expires_at>\n<value>
    return std::to_string(e.expires_at) + "\n" + e.value;
}

inline CacheEntry cache_decode_entry(const std::string &raw) {
    auto nl = raw.find('\n');
    if (nl == std::string::npos) return CacheEntry{raw, 0};
    CacheEntry e;
    e.expires_at = std::stoll(raw.substr(0, nl));
    e.value      = raw.substr(nl + 1);
    return e;
}
} // namespace detail

// ---------------------------------------------------------------------------
// ArrayDriver — in-memory, thread-safe
// ---------------------------------------------------------------------------
class ArrayCacheDriver : public CacheDriver {
public:
    bool put(const std::string &key, const std::string &value, int64_t ttl) override {
        std::lock_guard lock(mu_);
        int64_t expires_at = ttl > 0 ? detail::cache_now() + ttl : 0;
        store_[key] = CacheEntry{value, expires_at};
        return true;
    }

    std::optional<std::string> get(const std::string &key) override {
        std::lock_guard lock(mu_);
        auto it = store_.find(key);
        if (it == store_.end()) return std::nullopt;
        if (it->second.expired(detail::cache_now())) {
            store_.erase(it);
            return std::nullopt;
        }
        return it->second.value;
    }

    bool has(const std::string &key) override {
        return get(key).has_value();
    }

    bool forget(const std::string &key) override {
        std::lock_guard lock(mu_);
        return store_.erase(key) > 0;
    }

    void flush() override {
        std::lock_guard lock(mu_);
        store_.clear();
    }

    bool increment(const std::string &key, int64_t by, int64_t &result) override {
        std::lock_guard lock(mu_);
        auto it = store_.find(key);
        int64_t current = 0;
        int64_t expires_at = 0;
        if (it != store_.end() && !it->second.expired(detail::cache_now())) {
            current    = std::stoll(it->second.value);
            expires_at = it->second.expires_at;
        }
        result = current + by;
        store_[key] = CacheEntry{std::to_string(result), expires_at};
        return true;
    }

    bool decrement(const std::string &key, int64_t by, int64_t &result) override {
        return increment(key, -by, result);
    }

    // Test helper: inject an already-expired entry
    void inject_expired(const std::string &key, const std::string &value) {
        std::lock_guard lock(mu_);
        store_[key] = CacheEntry{value, detail::cache_now() - 1};
    }

private:
    std::mutex mu_;
    std::unordered_map<std::string, CacheEntry> store_;
};

// ---------------------------------------------------------------------------
// FileCacheDriver — file-based, one file per key
// ---------------------------------------------------------------------------
class FileCacheDriver : public CacheDriver {
public:
    explicit FileCacheDriver(std::filesystem::path dir) : dir_(std::move(dir)) {
        std::filesystem::create_directories(dir_);
    }

    bool put(const std::string &key, const std::string &value, int64_t ttl) override {
        validate_key(key);
        int64_t expires_at = ttl > 0 ? detail::cache_now() + ttl : 0;
        CacheEntry e{value, expires_at};
        auto tmp = path(key); tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
            if (!f) throw CacheException("Cannot write cache file: " + tmp.string());
            f << detail::cache_encode_entry(e);
        }
        std::filesystem::rename(tmp, path(key));
        return true;
    }

    std::optional<std::string> get(const std::string &key) override {
        validate_key(key);
        std::ifstream f(path(key), std::ios::binary);
        if (!f) return std::nullopt;
        std::string raw((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        auto e = detail::cache_decode_entry(raw);
        if (e.expired(detail::cache_now())) {
            std::filesystem::remove(path(key));
            return std::nullopt;
        }
        return e.value;
    }

    bool has(const std::string &key) override {
        return get(key).has_value();
    }

    bool forget(const std::string &key) override {
        validate_key(key);
        return std::filesystem::remove(path(key));
    }

    void flush() override {
        for (const auto &entry : std::filesystem::directory_iterator(dir_))
            if (entry.is_regular_file()) std::filesystem::remove(entry.path());
    }

    bool increment(const std::string &key, int64_t by, int64_t &result) override {
        std::lock_guard lock(mu_);
        int64_t current    = 0;
        int64_t expires_at = 0;
        {
            std::ifstream f(path(key), std::ios::binary);
            if (f) {
                std::string raw((std::istreambuf_iterator<char>(f)),
                                 std::istreambuf_iterator<char>());
                auto e = detail::cache_decode_entry(raw);
                if (!e.expired(detail::cache_now())) {
                    current    = std::stoll(e.value);
                    expires_at = e.expires_at;
                }
            }
        }
        result = current + by;
        put_locked(key, std::to_string(result), expires_at);
        return true;
    }

    bool decrement(const std::string &key, int64_t by, int64_t &result) override {
        return increment(key, -by, result);
    }

private:
    std::filesystem::path dir_;
    std::mutex mu_;

    std::filesystem::path path(const std::string &key) const {
        return dir_ / (key + ".cache");
    }

    static void validate_key(const std::string &key) {
        if (key.empty() || key.size() > 250)
            throw CacheException("Cache key length invalid");
        for (char c : key)
            if (c == '/' || c == '\\' || c == '\0')
                throw CacheException("Cache key contains invalid character");
    }

    void put_locked(const std::string &key, const std::string &value, int64_t expires_at) {
        auto tmp = path(key); tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
            f << detail::cache_encode_entry({value, expires_at});
        }
        std::filesystem::rename(tmp, path(key));
    }
};

// ---------------------------------------------------------------------------
// Cache — facade wrapping a CacheDriver
// ---------------------------------------------------------------------------
class Cache {
public:
    explicit Cache(std::unique_ptr<CacheDriver> driver)
        : driver_(std::move(driver)) {}

    static Cache array() { return Cache{std::make_unique<ArrayCacheDriver>()}; }

    static Cache file(const std::filesystem::path &dir) {
        return Cache{std::make_unique<FileCacheDriver>(dir)};
    }

    // ---- core ops ---------------------------------------------------------
    bool put(const std::string &key, const std::string &value, int64_t ttl_seconds = 0) {
        return driver_->put(key, value, ttl_seconds);
    }

    std::optional<std::string> get(const std::string &key) const {
        return driver_->get(key);
    }

    std::string get(const std::string &key, const std::string &fallback) const {
        return driver_->get(key).value_or(fallback);
    }

    bool has(const std::string &key) const { return driver_->has(key); }

    bool forget(const std::string &key) { return driver_->forget(key); }

    void flush() { driver_->flush(); }

    bool forever(const std::string &key, const std::string &value) {
        return driver_->put(key, value, 0);  // 0 = no expiry
    }

    // ---- remember ---------------------------------------------------------
    // Returns cached value, computing and storing it via fn if absent/expired.
    std::string remember(const std::string &key, int64_t ttl_seconds,
                         std::function<std::string()> fn) {
        if (auto v = driver_->get(key)) return *v;
        std::string computed = fn();
        driver_->put(key, computed, ttl_seconds);
        return computed;
    }

    // remember_forever: no TTL
    std::string remember_forever(const std::string &key,
                                 std::function<std::string()> fn) {
        return remember(key, 0, std::move(fn));
    }

    // ---- integer ops ------------------------------------------------------
    int64_t increment(const std::string &key, int64_t by = 1) {
        int64_t result = 0;
        driver_->increment(key, by, result);
        return result;
    }

    int64_t decrement(const std::string &key, int64_t by = 1) {
        int64_t result = 0;
        driver_->decrement(key, by, result);
        return result;
    }

    // ---- atomic locks -----------------------------------------------------
    // Returns an AtomicLock; call acquire() to obtain it.
    AtomicLock lock(const std::string &name, int64_t ttl_seconds = 10) {
        // Generate a unique owner token using RAND_bytes if available
        std::string owner = generate_token();
        return AtomicLock{*driver_, name, ttl_seconds, std::move(owner)};
    }

    // ---- pull (get + forget) -----------------------------------------------
    std::optional<std::string> pull(const std::string &key) {
        auto val = driver_->get(key);
        if (val) driver_->forget(key);
        return val;
    }
    std::string pull(const std::string &key, const std::string &fallback) {
        return pull(key).value_or(fallback);
    }

    // ---- add (store only if key doesn't exist) -----------------------------
    bool add(const std::string &key, const std::string &value, int64_t ttl_seconds = 0) {
        if (driver_->has(key)) return false;
        return driver_->put(key, value, ttl_seconds);
    }

    // ---- missing (inverse of has) ------------------------------------------
    bool missing(const std::string &key) const { return !driver_->has(key); }

    // ---- many / put_many ---------------------------------------------------
    std::unordered_map<std::string, std::optional<std::string>>
    many(const std::vector<std::string> &keys) const {
        std::unordered_map<std::string, std::optional<std::string>> result;
        for (const auto &k : keys)
            result[k] = driver_->get(k);
        return result;
    }

    void put_many(const std::unordered_map<std::string, std::string> &values, int64_t ttl_seconds = 0) {
        for (const auto &[k, v] : values)
            driver_->put(k, v, ttl_seconds);
    }

    // ---- forget_many -------------------------------------------------------
    void forget_many(const std::vector<std::string> &keys) {
        for (const auto &k : keys)
            driver_->forget(k);
    }

    CacheDriver &driver() { return *driver_; }

private:
    std::unique_ptr<CacheDriver> driver_;

    static std::string generate_token() {
        uint8_t buf[8];
#if __has_include(<openssl/rand.h>)
        RAND_bytes(buf, sizeof(buf));
#else
        if (FILE *f = std::fopen("/dev/urandom", "rb")) {
            (void)std::fread(buf, 1, sizeof(buf), f);
            std::fclose(f);
        }
#endif
        static constexpr char hex[] = "0123456789abcdef";
        std::string tok;
        tok.reserve(16);
        for (uint8_t b : buf) { tok += hex[b >> 4]; tok += hex[b & 0xF]; }
        return tok;
    }
};

} // namespace caramel
