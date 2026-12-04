#pragma once
// caramel/session/session.hpp — HTTP session (cookie-backed, driver-agnostic)

#include <cstdint>
#include <cstdio>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#if __has_include(<openssl/rand.h>)
#  include <openssl/rand.h>
#endif

namespace caramel {

class SessionException : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// SessionDriver interface
// ---------------------------------------------------------------------------
struct SessionDriver {
    virtual ~SessionDriver() = default;
    virtual std::unordered_map<std::string, std::string> read(const std::string &id)   = 0;
    virtual void write(const std::string &id,
                       const std::unordered_map<std::string, std::string> &data)       = 0;
    virtual void destroy(const std::string &id)                                        = 0;
};

// ---------------------------------------------------------------------------
// Session — the per-request session bag
// ---------------------------------------------------------------------------
class Session {
public:
    Session(std::string id, SessionDriver &driver)
        : id_(std::move(id)), driver_(driver) {
        data_ = driver_.read(id_);
        // Restore aging flash keys from persisted metadata
        auto it = data_.find("_flash_aging");
        if (it != data_.end()) {
            // Parse comma-separated list
            std::string aging = it->second;
            size_t pos = 0;
            while (pos < aging.size()) {
                size_t comma = aging.find(',', pos);
                std::string k = aging.substr(pos, comma == std::string::npos
                                             ? std::string::npos : comma - pos);
                if (!k.empty()) old_flash_.insert(k);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
    }

    // ---- accessors --------------------------------------------------------
    const std::string &id() const noexcept { return id_; }

    std::optional<std::string> get(const std::string &key) const {
        auto it = data_.find(key);
        if (it == data_.end()) return std::nullopt;
        return it->second;
    }

    std::string get(const std::string &key, const std::string &fallback) const {
        auto it = data_.find(key);
        return it == data_.end() ? fallback : it->second;
    }

    bool has(const std::string &key) const { return data_.count(key) > 0; }

    const std::unordered_map<std::string, std::string> &all() const noexcept {
        return data_;
    }

    // ---- mutators ---------------------------------------------------------
    void put(const std::string &key, const std::string &value) {
        data_[key] = value;
        dirty_ = true;
    }

    void put(const std::string &key, int64_t value) {
        put(key, std::to_string(value));
    }

    void forget(const std::string &key) {
        dirty_ |= data_.erase(key) > 0;
    }

    void flush() {
        data_.clear();
        dirty_ = true;
    }

    // Check if key exists (even if value is empty).
    bool exists(const std::string &key) const { return data_.count(key) > 0; }

    // Check if key does NOT exist.
    bool missing(const std::string &key) const { return !exists(key); }

    // Get and remove value from session.
    std::optional<std::string> pull(const std::string &key) {
        auto it = data_.find(key);
        if (it == data_.end()) return std::nullopt;
        std::string val = std::move(it->second);
        data_.erase(it);
        dirty_ = true;
        return val;
    }
    std::string pull(const std::string &key, const std::string &fallback) {
        auto val = pull(key);
        return val.value_or(fallback);
    }

    // Push a value onto a session array (comma-separated).
    void push(const std::string &key, const std::string &value) {
        auto it = data_.find(key);
        if (it == data_.end()) {
            put(key, value);
        } else {
            put(key, it->second + "," + value);
        }
    }

    // Increment/decrement an integer session value.
    int64_t increment(const std::string &key, int64_t amount = 1) {
        int64_t val = 0;
        auto it = data_.find(key);
        if (it != data_.end()) {
            try { val = std::stoll(it->second); } catch (...) {}
        }
        val += amount;
        put(key, std::to_string(val));
        return val;
    }
    int64_t decrement(const std::string &key, int64_t amount = 1) {
        return increment(key, -amount);
    }

    // Flash data intended for the current request only.
    void now(const std::string &key, const std::string &value) {
        put(key, value);
        old_flash_.insert(key); // mark for immediate removal
    }

    // Keep flash data for one more request.
    void keep(std::initializer_list<std::string> keys) {
        for (const auto &k : keys) {
            new_flash_.insert(k);
            old_flash_.erase(k);
        }
    }

    // Re-flash all current flash data.
    void reflash() {
        for (const auto &k : old_flash_)
            new_flash_.insert(k);
        old_flash_.clear();
    }

    // Invalidate the session (flush + regenerate).
    std::string invalidate() {
        flush();
        return regenerate(true);
    }

    // ---- flash (read once) ------------------------------------------------
    void flash(const std::string &key, const std::string &value) {
        put(key, value);
        new_flash_.insert(key);
    }

    // ---- persistence ------------------------------------------------------
    void save() {
        // Age old flash: remove keys that weren't re-flashed this request
        for (const std::string &k : old_flash_) {
            if (!new_flash_.count(k)) data_.erase(k);
        }
        old_flash_ = new_flash_;
        new_flash_.clear();
        // Persist the aging set so the next request can age it
        if (old_flash_.empty()) {
            data_.erase("_flash_aging");
        } else {
            std::string aging;
            for (const std::string &k : old_flash_) {
                if (!aging.empty()) aging += ',';
                aging += k;
            }
            data_["_flash_aging"] = aging;
        }
        driver_.write(id_, data_);
        dirty_ = false;
    }

    bool is_dirty() const noexcept { return dirty_; }

    // ---- regenerate session ID --------------------------------------------
    std::string regenerate(bool destroy_old = false) {
        std::string old_id = id_;
        id_ = generate_id();
        if (destroy_old) driver_.destroy(old_id);
        dirty_ = true;
        return id_;
    }

    // ---- static ID generator (40 lowercase hex chars = 160 bits) ----------
    static std::string generate_id() {
        uint8_t buf[20];
        bool ok = false;
#if __has_include(<openssl/rand.h>)
        ok = RAND_bytes(buf, sizeof(buf)) == 1;
#endif
        if (!ok) {
            if (FILE *f = std::fopen("/dev/urandom", "rb")) {
                ok = std::fread(buf, 1, sizeof(buf), f) == sizeof(buf);
                std::fclose(f);
            }
        }
        if (!ok) throw SessionException("Failed to generate session ID");
        static constexpr char hex[] = "0123456789abcdef";
        std::string id;
        id.reserve(40);
        for (uint8_t b : buf) { id += hex[b >> 4]; id += hex[b & 0xF]; }
        return id;
    }

private:
    std::string    id_;
    SessionDriver &driver_;
    std::unordered_map<std::string, std::string> data_;
    std::set<std::string> new_flash_;
    std::set<std::string> old_flash_;
    bool dirty_ = false;
};

} // namespace caramel
