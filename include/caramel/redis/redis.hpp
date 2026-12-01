// caramel/redis/redis.hpp — Redis client using RESP protocol over POSIX sockets
//
// Implements the Redis Serialization Protocol (RESP2) with:
//   - RespValue: dynamic RESP value (simple string, error, integer, bulk, array)
//   - RespEncoder: encodes commands to RESP wire format
//   - RespDecoder: decodes RESP responses from a buffer
//   - RedisConnection: low-level TCP connection with send/receive
//   - Redis: high-level client with common commands (get/set/del/expire/incr etc.)
//
// No external dependencies beyond POSIX sockets; requires C++23.
// Thread-safety: one Redis instance per thread (not thread-safe).
#pragma once
#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

// POSIX socket headers
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace caramel::redis {

// ===========================================================================
// RESP value types
// ===========================================================================
struct RespError { std::string message; };

class RespValue {
public:
    using Null    = std::monostate;
    using Storage = std::variant<Null, std::string, int64_t, RespError,
                                 std::vector<RespValue>>;

    RespValue() = default;
    explicit RespValue(std::string s) : storage_(std::move(s)) {}
    explicit RespValue(int64_t i)     : storage_(i) {}
    explicit RespValue(RespError e)   : storage_(std::move(e)) {}
    explicit RespValue(std::vector<RespValue> arr) : storage_(std::move(arr)) {}

    bool is_null()    const { return std::holds_alternative<Null>(storage_); }
    bool is_string()  const { return std::holds_alternative<std::string>(storage_); }
    bool is_integer() const { return std::holds_alternative<int64_t>(storage_); }
    bool is_error()   const { return std::holds_alternative<RespError>(storage_); }
    bool is_array()   const { return std::holds_alternative<std::vector<RespValue>>(storage_); }

    const std::string &as_string() const { return std::get<std::string>(storage_); }
    int64_t as_integer()           const { return std::get<int64_t>(storage_); }
    const RespError &as_error()    const { return std::get<RespError>(storage_); }
    const std::vector<RespValue> &as_array() const {
        return std::get<std::vector<RespValue>>(storage_);
    }
    std::size_t size() const {
        if (is_array()) return as_array().size();
        return 0;
    }
    const RespValue &operator[](std::size_t i) const { return as_array()[i]; }

    // Convenience: treat "OK" or integer as truthy
    bool ok() const {
        if (is_string()) return as_string() == "OK";
        if (is_integer()) return as_integer() != 0;
        return false;
    }

private:
    Storage storage_;
};

// ===========================================================================
// RESP encoder — serialize commands to RESP wire format
// ===========================================================================
class RespEncoder {
public:
    // Encode a command array: *N\r\n$len\r\narg\r\n...
    static std::string encode(const std::vector<std::string> &args) {
        std::string out;
        out += '*';
        out += std::to_string(args.size());
        out += "\r\n";
        for (const auto &a : args) {
            out += '$';
            out += std::to_string(a.size());
            out += "\r\n";
            out += a;
            out += "\r\n";
        }
        return out;
    }
};

// ===========================================================================
// RESP decoder — parse RESP from a byte buffer
// ===========================================================================
class RespDecoder {
public:
    explicit RespDecoder(std::string_view buf) : buf_(buf), pos_(0) {}

    // Returns parsed value. Throws if the buffer is incomplete or invalid.
    RespValue decode() {
        if (pos_ >= buf_.size())
            throw std::runtime_error("RESP: empty buffer");
        char type = buf_[pos_++];
        switch (type) {
        case '+': return read_simple_string();
        case '-': return RespValue(RespError{std::string(read_line())});
        case ':': return read_integer();
        case '$': return read_bulk();
        case '*': return read_array();
        default:
            throw std::runtime_error(std::string("RESP: unknown type '") + type + "'");
        }
    }

    std::size_t consumed() const { return pos_; }

private:
    std::string_view buf_;
    std::size_t pos_;

    std::string_view read_line() {
        auto end = buf_.find("\r\n", pos_);
        if (end == std::string_view::npos)
            throw std::runtime_error("RESP: incomplete line");
        auto line = buf_.substr(pos_, end - pos_);
        pos_ = end + 2;
        return line;
    }

    RespValue read_simple_string() {
        return RespValue(std::string(read_line()));
    }

    RespValue read_integer() {
        auto line = read_line();
        int64_t v = 0;
        bool neg = !line.empty() && line[0] == '-';
        for (char c : line) {
            if (c == '-') continue;
            v = v * 10 + (c - '0');
        }
        return RespValue(neg ? -v : v);
    }

    RespValue read_bulk() {
        auto len_line = read_line();
        int64_t len = 0;
        bool neg = !len_line.empty() && len_line[0] == '-';
        for (char c : len_line) {
            if (c == '-') continue;
            len = len * 10 + (c - '0');
        }
        if (neg) return RespValue(); // null bulk string
        if (pos_ + static_cast<std::size_t>(len) + 2 > buf_.size())
            throw std::runtime_error("RESP: incomplete bulk string");
        std::string s(buf_.substr(pos_, static_cast<std::size_t>(len)));
        pos_ += static_cast<std::size_t>(len) + 2; // skip \r\n
        return RespValue(std::move(s));
    }

    RespValue read_array() {
        auto count_line = read_line();
        int64_t count = 0;
        bool neg = !count_line.empty() && count_line[0] == '-';
        for (char c : count_line) {
            if (c == '-') continue;
            count = count * 10 + (c - '0');
        }
        if (neg) return RespValue(); // null array
        std::vector<RespValue> arr;
        arr.reserve(static_cast<std::size_t>(count));
        for (int64_t i = 0; i < count; ++i)
            arr.push_back(decode());
        return RespValue(std::move(arr));
    }
};

// ===========================================================================
// RedisConnection — raw TCP connection with blocking send/receive
// ===========================================================================
class RedisConnection {
public:
    static constexpr int DEFAULT_PORT = 6379;
    static constexpr int RECV_BUF    = 65536;

    explicit RedisConnection(const std::string &host = "127.0.0.1",
                             int port = DEFAULT_PORT)
        : host_(host), port_(port) {
        connect();
    }

    ~RedisConnection() {
        if (fd_ >= 0) ::close(fd_);
    }

    RedisConnection(const RedisConnection &) = delete;
    RedisConnection &operator=(const RedisConnection &) = delete;
    RedisConnection(RedisConnection &&o) noexcept : fd_(o.fd_), host_(std::move(o.host_)), port_(o.port_) {
        o.fd_ = -1;
    }

    bool connected() const { return fd_ >= 0; }

    // Send a raw RESP command string; return decoded response.
    RespValue send(const std::vector<std::string> &args) {
        if (fd_ < 0) throw std::runtime_error("Redis: not connected");
        std::string cmd = RespEncoder::encode(args);
        if (::write(fd_, cmd.data(), cmd.size()) < 0)
            throw std::runtime_error("Redis: write failed: " + std::string(strerror(errno)));
        return receive();
    }

private:
    int fd_ = -1;
    std::string host_;
    int port_;
    std::string recv_buf_;

    void connect() {
        struct addrinfo hints{}, *res = nullptr;
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        if (::getaddrinfo(host_.c_str(), std::to_string(port_).c_str(), &hints, &res) != 0)
            throw std::runtime_error("Redis: failed to resolve " + host_);
        fd_ = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (fd_ < 0) {
            ::freeaddrinfo(res);
            throw std::runtime_error("Redis: socket() failed");
        }
        if (::connect(fd_, res->ai_addr, res->ai_addrlen) != 0) {
            ::freeaddrinfo(res);
            ::close(fd_);
            fd_ = -1;
            throw std::runtime_error("Redis: connect() failed: " + std::string(strerror(errno)));
        }
        ::freeaddrinfo(res);
    }

    RespValue receive() {
        char tmp[RECV_BUF];
        while (true) {
            // Try to decode from buffer
            if (!recv_buf_.empty()) {
                try {
                    RespDecoder dec(recv_buf_);
                    auto val = dec.decode();
                    recv_buf_.erase(0, dec.consumed());
                    return val;
                } catch (const std::runtime_error &) {
                    // Incomplete; read more data
                }
            }
            ssize_t n = ::read(fd_, tmp, sizeof(tmp));
            if (n <= 0)
                throw std::runtime_error("Redis: connection closed");
            recv_buf_.append(tmp, static_cast<std::size_t>(n));
        }
    }
};

// ===========================================================================
// Redis — high-level client
// ===========================================================================
class Redis {
public:
    explicit Redis(const std::string &host = "127.0.0.1",
                   int port = RedisConnection::DEFAULT_PORT)
        : conn_(host, port) {}

    // --- Connection ---
    bool ping() {
        auto r = conn_.send({"PING"});
        return r.is_string() && r.as_string() == "PONG";
    }

    // --- String commands ---
    bool set(const std::string &key, const std::string &value) {
        return conn_.send({"SET", key, value}).ok();
    }
    bool set(const std::string &key, const std::string &value,
             std::chrono::seconds ttl) {
        return conn_.send({"SET", key, value, "EX", std::to_string(ttl.count())}).ok();
    }
    std::optional<std::string> get(const std::string &key) {
        auto r = conn_.send({"GET", key});
        if (r.is_null()) return std::nullopt;
        return r.as_string();
    }
    int64_t del(const std::vector<std::string> &keys) {
        std::vector<std::string> cmd = {"DEL"};
        cmd.insert(cmd.end(), keys.begin(), keys.end());
        return conn_.send(cmd).as_integer();
    }
    int64_t del(const std::string &key) { return del(std::vector<std::string>{key}); }
    bool exists(const std::string &key) {
        return conn_.send({"EXISTS", key}).as_integer() > 0;
    }
    bool expire(const std::string &key, std::chrono::seconds ttl) {
        return conn_.send({"EXPIRE", key, std::to_string(ttl.count())}).as_integer() == 1;
    }
    int64_t ttl(const std::string &key) {
        return conn_.send({"TTL", key}).as_integer();
    }
    int64_t incr(const std::string &key) {
        return conn_.send({"INCR", key}).as_integer();
    }
    int64_t incrby(const std::string &key, int64_t amount) {
        return conn_.send({"INCRBY", key, std::to_string(amount)}).as_integer();
    }
    int64_t decr(const std::string &key) {
        return conn_.send({"DECR", key}).as_integer();
    }
    bool mset(const std::unordered_map<std::string, std::string> &kvs) {
        std::vector<std::string> cmd = {"MSET"};
        for (const auto &[k, v] : kvs) { cmd.push_back(k); cmd.push_back(v); }
        return conn_.send(cmd).ok();
    }
    std::vector<std::optional<std::string>> mget(const std::vector<std::string> &keys) {
        std::vector<std::string> cmd = {"MGET"};
        cmd.insert(cmd.end(), keys.begin(), keys.end());
        auto r = conn_.send(cmd);
        std::vector<std::optional<std::string>> result;
        for (const auto &v : r.as_array())
            result.push_back(v.is_null() ? std::nullopt : std::make_optional(v.as_string()));
        return result;
    }

    // --- List commands ---
    int64_t lpush(const std::string &key, const std::string &value) {
        return conn_.send({"LPUSH", key, value}).as_integer();
    }
    int64_t rpush(const std::string &key, const std::string &value) {
        return conn_.send({"RPUSH", key, value}).as_integer();
    }
    std::optional<std::string> lpop(const std::string &key) {
        auto r = conn_.send({"LPOP", key});
        if (r.is_null()) return std::nullopt;
        return r.as_string();
    }
    std::optional<std::string> rpop(const std::string &key) {
        auto r = conn_.send({"RPOP", key});
        if (r.is_null()) return std::nullopt;
        return r.as_string();
    }
    int64_t llen(const std::string &key) {
        return conn_.send({"LLEN", key}).as_integer();
    }
    std::vector<std::string> lrange(const std::string &key, int64_t start, int64_t stop) {
        auto r = conn_.send({"LRANGE", key, std::to_string(start), std::to_string(stop)});
        std::vector<std::string> result;
        for (const auto &v : r.as_array()) result.push_back(v.as_string());
        return result;
    }

    // --- Hash commands ---
    bool hset(const std::string &key, const std::string &field, const std::string &value) {
        return conn_.send({"HSET", key, field, value}).as_integer() >= 0;
    }
    std::optional<std::string> hget(const std::string &key, const std::string &field) {
        auto r = conn_.send({"HGET", key, field});
        if (r.is_null()) return std::nullopt;
        return r.as_string();
    }
    bool hdel(const std::string &key, const std::string &field) {
        return conn_.send({"HDEL", key, field}).as_integer() == 1;
    }
    std::unordered_map<std::string, std::string> hgetall(const std::string &key) {
        auto r = conn_.send({"HGETALL", key});
        std::unordered_map<std::string, std::string> result;
        const auto &arr = r.as_array();
        for (std::size_t i = 0; i + 1 < arr.size(); i += 2)
            result[arr[i].as_string()] = arr[i + 1].as_string();
        return result;
    }

    // --- Server commands ---
    bool flush_db() { return conn_.send({"FLUSHDB"}).ok(); }
    std::string info(const std::string &section = "") {
        if (section.empty()) return conn_.send({"INFO"}).as_string();
        return conn_.send({"INFO", section}).as_string();
    }

    // Raw command passthrough
    RespValue command(std::vector<std::string> args) {
        return conn_.send(std::move(args));
    }

private:
    RedisConnection conn_;
};

// ===========================================================================
// try_connect — attempt a connection; return nullopt if Redis is unavailable
// ===========================================================================
inline std::optional<Redis> try_connect(const std::string &host = "127.0.0.1",
                                         int port = RedisConnection::DEFAULT_PORT) {
    try {
        return Redis(host, port);
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

} // namespace caramel::redis
