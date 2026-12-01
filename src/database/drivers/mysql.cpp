/// MySQL wire protocol client implementation.
/// Reference: https://dev.mysql.com/doc/dev/mysql-server/latest/PAGE_PROTOCOL.html
#include <caramel/database/drivers/mysql.hpp>
#include <caramel/database/row.hpp>

#include <openssl/evp.h>
#include <openssl/sha.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::db {

// ---------------------------------------------------------------------------
// Error
// ---------------------------------------------------------------------------
class MySQLError : public DatabaseError {
  public:
    using DatabaseError::DatabaseError;
};

// ---------------------------------------------------------------------------
// Low-level I/O helpers
// ---------------------------------------------------------------------------
static void send_all(int fd, const uint8_t *data, size_t len) {
    while (len > 0) {
        ssize_t n = ::write(fd, data, len);
        if (n <= 0)
            throw MySQLError("MySQL write failed");
        data += n;
        len  -= static_cast<size_t>(n);
    }
}

static void recv_all(int fd, uint8_t *buf, size_t len) {
    while (len > 0) {
        ssize_t n = ::read(fd, buf, len);
        if (n <= 0)
            throw MySQLError("MySQL read failed or connection closed");
        buf += n;
        len -= static_cast<size_t>(n);
    }
}

// ---------------------------------------------------------------------------
// Packet framing
// ---------------------------------------------------------------------------
struct Packet {
    uint8_t  seq{0};
    std::vector<uint8_t> payload;
};

static Packet recv_packet(int fd) {
    uint8_t hdr[4];
    recv_all(fd, hdr, 4);
    uint32_t len = static_cast<uint32_t>(hdr[0])
                 | (static_cast<uint32_t>(hdr[1]) << 8)
                 | (static_cast<uint32_t>(hdr[2]) << 16);
    uint8_t seq = hdr[3];
    std::vector<uint8_t> payload(len);
    if (len > 0)
        recv_all(fd, payload.data(), len);
    return {seq, std::move(payload)};
}

static void send_packet(int fd, uint8_t seq, const std::vector<uint8_t> &data) {
    uint32_t len = static_cast<uint32_t>(data.size());
    uint8_t hdr[4] = {
        static_cast<uint8_t>(len & 0xFF),
        static_cast<uint8_t>((len >> 8) & 0xFF),
        static_cast<uint8_t>((len >> 16) & 0xFF),
        seq
    };
    send_all(fd, hdr, 4);
    if (!data.empty())
        send_all(fd, data.data(), data.size());
}

// ---------------------------------------------------------------------------
// Payload readers
// ---------------------------------------------------------------------------
struct Reader {
    const uint8_t *cur;
    const uint8_t *end;

    explicit Reader(const std::vector<uint8_t> &v)
        : cur(v.data()), end(v.data() + v.size()) {}

    bool empty() const noexcept { return cur >= end; }
    size_t remaining() const noexcept { return static_cast<size_t>(end - cur); }

    uint8_t read_u8() {
        if (cur >= end) throw MySQLError("MySQL protocol: unexpected end of packet");
        return *cur++;
    }
    uint16_t read_le16() {
        uint16_t v = static_cast<uint16_t>(read_u8());
        v |= static_cast<uint16_t>(read_u8()) << 8;
        return v;
    }
    uint32_t read_le32() {
        uint32_t v = read_u8();
        v |= static_cast<uint32_t>(read_u8()) << 8;
        v |= static_cast<uint32_t>(read_u8()) << 16;
        v |= static_cast<uint32_t>(read_u8()) << 24;
        return v;
    }
    std::string read_cstr() {
        const uint8_t *s = cur;
        while (cur < end && *cur != 0) ++cur;
        std::string r(reinterpret_cast<const char *>(s),
                      static_cast<size_t>(cur - s));
        if (cur < end) ++cur; // consume NUL
        return r;
    }
    std::string read_bytes(size_t n) {
        if (remaining() < n) throw MySQLError("MySQL protocol: packet too short");
        std::string r(reinterpret_cast<const char *>(cur), n);
        cur += n;
        return r;
    }
    void skip(size_t n) {
        if (remaining() < n) throw MySQLError("MySQL protocol: skip past end");
        cur += n;
    }
    // Length-encoded integer
    uint64_t read_lenenc() {
        uint8_t first = read_u8();
        if (first < 0xFB) return first;
        if (first == 0xFC) {
            uint64_t v = read_u8();
            v |= static_cast<uint64_t>(read_u8()) << 8;
            return v;
        }
        if (first == 0xFD) {
            uint64_t v = read_u8();
            v |= static_cast<uint64_t>(read_u8()) << 8;
            v |= static_cast<uint64_t>(read_u8()) << 16;
            return v;
        }
        // 0xFE: 8-byte
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i)
            v |= static_cast<uint64_t>(read_u8()) << (8 * i);
        return v;
    }
    // Length-encoded string
    std::optional<std::string> read_lenenc_str() {
        uint8_t first = *cur;
        if (first == 0xFB) { ++cur; return std::nullopt; } // NULL
        uint64_t len = read_lenenc();
        if (remaining() < len) throw MySQLError("MySQL protocol: lenenc string too short");
        std::string r(reinterpret_cast<const char *>(cur), len);
        cur += len;
        return r;
    }
    std::string read_rest() {
        std::string r(reinterpret_cast<const char *>(cur),
                      static_cast<size_t>(end - cur));
        cur = end;
        return r;
    }
};

// ---------------------------------------------------------------------------
// SHA1 auth helpers (mysql_native_password)
// ---------------------------------------------------------------------------
// SHA1 via EVP (OpenSSL 3.0 compatible, avoids deprecated SHA1_Init etc.)
static void sha1_evp(const void *data, size_t len, uint8_t out[SHA_DIGEST_LENGTH]) {
    unsigned int outlen = SHA_DIGEST_LENGTH;
    EVP_Digest(data, len, out, &outlen, EVP_sha1(), nullptr);
}

// token = SHA1(password) XOR SHA1(challenge + SHA1(SHA1(password)))
static std::vector<uint8_t> mysql_native_auth(const std::string &password,
                                               const std::string &challenge) {
    if (password.empty()) return {};

    uint8_t sha1_pw[SHA_DIGEST_LENGTH];
    sha1_evp(password.data(), password.size(), sha1_pw);

    uint8_t sha1_sha1_pw[SHA_DIGEST_LENGTH];
    sha1_evp(sha1_pw, SHA_DIGEST_LENGTH, sha1_sha1_pw);

    // SHA1(challenge || SHA1(SHA1(password)))
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr);
    EVP_DigestUpdate(ctx, challenge.data(), challenge.size());
    EVP_DigestUpdate(ctx, sha1_sha1_pw, SHA_DIGEST_LENGTH);
    uint8_t tmp[SHA_DIGEST_LENGTH];
    unsigned int tmplen = SHA_DIGEST_LENGTH;
    EVP_DigestFinal_ex(ctx, tmp, &tmplen);
    EVP_MD_CTX_free(ctx);

    std::vector<uint8_t> token(SHA_DIGEST_LENGTH);
    for (int i = 0; i < SHA_DIGEST_LENGTH; ++i)
        token[static_cast<size_t>(i)] = sha1_pw[i] ^ tmp[i];
    return token;
}

// ---------------------------------------------------------------------------
// Payload builder
// ---------------------------------------------------------------------------
struct Builder {
    std::vector<uint8_t> data;

    void put_u8(uint8_t v)  { data.push_back(v); }
    void put_le16(uint16_t v) {
        data.push_back(v & 0xFF);
        data.push_back((v >> 8) & 0xFF);
    }
    void put_le32(uint32_t v) {
        data.push_back(v & 0xFF);
        data.push_back((v >> 8) & 0xFF);
        data.push_back((v >> 16) & 0xFF);
        data.push_back((v >> 24) & 0xFF);
    }
    void put_bytes(const void *p, size_t n) {
        const auto *b = static_cast<const uint8_t *>(p);
        data.insert(data.end(), b, b + n);
    }
    void put_str(const std::string &s)  { put_bytes(s.data(), s.size()); }
    void put_cstr(const std::string &s) { put_str(s); data.push_back(0); }
    void put_zeros(size_t n)             { data.insert(data.end(), n, 0); }
};

// ---------------------------------------------------------------------------
// Value -> SQL string interpolation (text protocol; no prepared-stmt needed)
// ---------------------------------------------------------------------------
static std::string escape_mysql_string(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '\'';
    for (char c : s) {
        switch (c) {
        case '\'': out += "\\'";  break;
        case '\\': out += "\\\\"; break;
        case '\0': out += "\\0";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case 26:   out += "\\Z";  break;
        default:   out += c;
        }
    }
    out += '\'';
    return out;
}

static std::string interpolate(const std::string &sql,
                                const std::vector<Value> &bindings) {
    if (bindings.empty()) return sql;
    std::string result;
    result.reserve(sql.size());
    size_t bi = 0;
    for (size_t i = 0; i < sql.size(); ++i) {
        if (sql[i] == '?' && bi < bindings.size()) {
            const Value &v = bindings[bi++];
            if (std::holds_alternative<std::nullptr_t>(v)) {
                result += "NULL";
            } else if (auto *p = std::get_if<int64_t>(&v)) {
                result += std::to_string(*p);
            } else if (auto *p = std::get_if<double>(&v)) {
                result += std::to_string(*p);
            } else if (auto *p = std::get_if<std::string>(&v)) {
                result += escape_mysql_string(*p);
            } else if (auto *p = std::get_if<std::vector<uint8_t>>(&v)) {
                // hex literal: X'DEADBEEF'
                result += "X'";
                static const char hex[] = "0123456789ABCDEF";
                for (uint8_t b : *p) {
                    result += hex[b >> 4];
                    result += hex[b & 0xF];
                }
                result += '\'';
            }
        } else {
            result += sql[i];
        }
    }
    return result;
}

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------
struct MySQLConnection::Impl {
    int     fd = -1;
    int64_t last_insert_id = 0;
    bool    in_transaction  = false;

    explicit Impl(const MySQLConfig &cfg) {
        connect(cfg);
    }
    ~Impl() { if (fd >= 0) ::close(fd); }

    void connect(const MySQLConfig &cfg) {
        // Resolve host
        addrinfo hints{};
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo *res = nullptr;
        std::string port_str = std::to_string(cfg.port);
        int rc = ::getaddrinfo(cfg.host.c_str(), port_str.c_str(), &hints, &res);
        if (rc != 0)
            throw MySQLError("MySQL: cannot resolve host '" + cfg.host + "': " +
                             ::gai_strerror(rc));

        for (addrinfo *a = res; a != nullptr; a = a->ai_next) {
            fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (fd < 0) continue;
            if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
            ::close(fd);
            fd = -1;
        }
        ::freeaddrinfo(res);
        if (fd < 0)
            throw MySQLError("MySQL: cannot connect to " + cfg.host + ":" + port_str);

        handshake(cfg);
    }

    void handshake(const MySQLConfig &cfg) {
        // Server greeting
        Packet greeting = recv_packet(fd);
        Reader r(greeting.payload);

        if (r.empty()) throw MySQLError("MySQL: empty greeting");
        uint8_t proto = r.read_u8();
        if (proto == 0xFF) {
            r.skip(2); // error code
            throw MySQLError("MySQL: server sent error during handshake");
        }
        if (proto != 0x0A)
            throw MySQLError(std::format("MySQL: unsupported protocol version {}", proto));

        std::string server_version = r.read_cstr();
        (void)server_version;
        uint32_t conn_id = r.read_le32();
        (void)conn_id;

        // auth-plugin-data part 1 (8 bytes)
        std::string auth_data = r.read_bytes(8);
        r.skip(1); // filler

        uint16_t cap_low  = r.read_le16();
        uint8_t  charset  = r.read_u8();
        (void)charset;
        uint16_t status   = r.read_le16();
        (void)status;
        uint16_t cap_high = r.read_le16();
        uint32_t caps = static_cast<uint32_t>(cap_low) | (static_cast<uint32_t>(cap_high) << 16);

        uint8_t auth_plugin_data_len = 0;
        if (caps & (1u << 19)) // CLIENT_PLUGIN_AUTH
            auth_plugin_data_len = r.read_u8();
        else
            r.skip(1);

        r.skip(10); // reserved

        // auth-plugin-data part 2
        size_t part2_len = std::max<size_t>(13, (auth_plugin_data_len > 8 ?
                                                   auth_plugin_data_len - 8 : 0));
        std::string auth_data2 = r.read_bytes(part2_len);
        // remove trailing NUL
        if (!auth_data2.empty() && auth_data2.back() == '\0')
            auth_data2.pop_back();
        auth_data += auth_data2;

        std::string auth_plugin;
        if (caps & (1u << 19))
            auth_plugin = r.read_cstr();

        // Build client capabilities
        const uint32_t CLIENT_LONG_PASSWORD     = 1u << 0;
        const uint32_t CLIENT_PROTOCOL_41       = 1u << 9;
        const uint32_t CLIENT_SECURE_CONNECTION = 1u << 15;
        const uint32_t CLIENT_PLUGIN_AUTH       = 1u << 19;
        const uint32_t CLIENT_CONNECT_WITH_DB   = 1u << 3;

        uint32_t client_caps = CLIENT_LONG_PASSWORD | CLIENT_PROTOCOL_41 |
                               CLIENT_SECURE_CONNECTION;
        if (!cfg.database.empty())
            client_caps |= CLIENT_CONNECT_WITH_DB;
        if (caps & CLIENT_PLUGIN_AUTH)
            client_caps |= CLIENT_PLUGIN_AUTH;

        // Compute auth response
        std::vector<uint8_t> auth_resp;
        bool use_native = (auth_plugin.empty() ||
                           auth_plugin == "mysql_native_password");
        if (use_native)
            auth_resp = mysql_native_auth(cfg.password, auth_data);
        // else: caching_sha2_password — not supported; throw if password non-empty
        else if (!cfg.password.empty())
            throw MySQLError("MySQL: auth plugin '" + auth_plugin +
                             "' not supported; use mysql_native_password");

        // Handshake Response
        Builder b;
        b.put_le32(client_caps);
        b.put_le32(0x01000000u); // max packet size
        b.put_u8(0x21);           // utf8 charset
        b.put_zeros(23);
        b.put_cstr(cfg.username);
        b.put_u8(static_cast<uint8_t>(auth_resp.size()));
        if (!auth_resp.empty())
            b.put_bytes(auth_resp.data(), auth_resp.size());
        if (!cfg.database.empty())
            b.put_cstr(cfg.database);
        if (caps & CLIENT_PLUGIN_AUTH)
            b.put_cstr(use_native ? "mysql_native_password" : auth_plugin);

        send_packet(fd, 1, b.data);

        // Read result
        Packet resp = recv_packet(fd);
        check_ok_or_err(resp);
    }

    // Check a response packet: OK (0x00) or ERR (0xFF)
    void check_ok_or_err(const Packet &pkt) {
        if (pkt.payload.empty())
            throw MySQLError("MySQL: empty response packet");
        uint8_t type = pkt.payload[0];
        if (type == 0xFF) {
            // ERR packet
            if (pkt.payload.size() < 3) throw MySQLError("MySQL: malformed ERR packet");
            uint16_t errcode = static_cast<uint16_t>(pkt.payload[1])
                             | (static_cast<uint16_t>(pkt.payload[2]) << 8);
            std::string msg;
            if (pkt.payload.size() > 9 && pkt.payload[3] == '#')
                msg.assign(reinterpret_cast<const char *>(pkt.payload.data() + 9),
                           pkt.payload.size() - 9);
            else
                msg.assign(reinterpret_cast<const char *>(pkt.payload.data() + 3),
                           pkt.payload.size() - 3);
            throw MySQLError(std::format("MySQL error {}: {}", errcode, msg));
        }
        if (type == 0x00 || type == 0xFE) {
            // OK or EOF — extract last_insert_id
            if (type == 0x00 && pkt.payload.size() > 1) {
                Reader r(pkt.payload);
                r.skip(1); // 0x00
                r.read_lenenc(); // affected rows
                last_insert_id = static_cast<int64_t>(r.read_lenenc());
            }
            return;
        }
        // Otherwise it's the start of a result set (column count)
    }

    // Send COM_QUERY and return raw packets
    std::vector<Packet> query_raw(const std::string &sql) {
        Builder b;
        b.put_u8(0x03); // COM_QUERY
        b.put_str(sql);
        send_packet(fd, 0, b.data);

        std::vector<Packet> pkts;
        while (true) {
            Packet p = recv_packet(fd);
            pkts.push_back(p);
            if (p.payload.empty()) break;
            uint8_t first = p.payload[0];
            // EOF: 0xFE with size < 9
            if (first == 0xFE && p.payload.size() < 9) break;
            // ERR
            if (first == 0xFF) break;
        }
        return pkts;
    }

    void run_no_result(const std::string &sql) {
        Builder b;
        b.put_u8(0x03); // COM_QUERY
        b.put_str(sql);
        send_packet(fd, 0, b.data);
        Packet resp = recv_packet(fd);
        check_ok_or_err(resp);
    }

    std::vector<Row> run_select(const std::string &sql) {
        Builder b;
        b.put_u8(0x03); // COM_QUERY
        b.put_str(sql);
        send_packet(fd, 0, b.data);

        // First packet: column count or OK/ERR
        Packet first = recv_packet(fd);
        if (first.payload.empty()) throw MySQLError("MySQL: empty first packet");
        uint8_t type = first.payload[0];
        if (type == 0xFF) {
            check_ok_or_err(first);
            return {};
        }
        if (type == 0x00) {
            // Not a SELECT (e.g. INSERT/UPDATE; return empty)
            check_ok_or_err(first);
            return {};
        }

        // Parse column count
        Reader cr(first.payload);
        uint64_t ncols = cr.read_lenenc();

        // Read column definitions
        std::vector<std::string> col_names;
        col_names.reserve(ncols);
        for (uint64_t i = 0; i < ncols; ++i) {
            Packet cpkt = recv_packet(fd);
            Reader r(cpkt.payload);
            r.read_lenenc_str(); // catalog
            r.read_lenenc_str(); // schema
            r.read_lenenc_str(); // table
            r.read_lenenc_str(); // org_table
            auto name = r.read_lenenc_str();
            col_names.push_back(name.value_or(""));
        }

        // EOF after column defs (may be absent with CLIENT_DEPRECATE_EOF)
        Packet eof1 = recv_packet(fd);
        if (!eof1.payload.empty() && eof1.payload[0] == 0xFE) {
            // consumed
        } else {
            // This packet might be the first data row; handle below
            // (not expected in basic protocol 4.1 without DEPRECATE_EOF)
        }

        // Read rows
        std::vector<Row> rows;
        while (true) {
            Packet rpkt = recv_packet(fd);
            if (rpkt.payload.empty()) break;
            uint8_t f = rpkt.payload[0];
            if (f == 0xFE && rpkt.payload.size() < 9) break; // EOF
            if (f == 0xFF) {
                check_ok_or_err(rpkt);
                break;
            }
            // Data row: each column is lenenc-string (NULL = 0xFB)
            Reader rr(rpkt.payload);
            std::vector<Value> vals;
            vals.reserve(ncols);
            for (uint64_t c = 0; c < ncols; ++c) {
                auto s = rr.read_lenenc_str();
                if (!s.has_value()) {
                    vals.emplace_back(nullptr);
                } else {
                    // Treat as string; callers can cast via as_int/as_real
                    vals.emplace_back(std::move(s.value()));
                }
            }
            rows.emplace_back(col_names, std::move(vals));
        }
        return rows;
    }
};

// ---------------------------------------------------------------------------
// MySQLConnection public API
// ---------------------------------------------------------------------------
MySQLConnection::MySQLConnection(MySQLConfig cfg)
    : impl_(std::make_unique<Impl>(std::move(cfg))) {}
MySQLConnection::~MySQLConnection() = default;
MySQLConnection::MySQLConnection(MySQLConnection &&) noexcept = default;
MySQLConnection &MySQLConnection::operator=(MySQLConnection &&) noexcept = default;

void MySQLConnection::execute(const std::string &sql,
                               const std::vector<Value> &bindings) {
    impl_->run_no_result(interpolate(sql, bindings));
}

std::vector<Row> MySQLConnection::select(const std::string &sql,
                                          const std::vector<Value> &bindings) {
    return impl_->run_select(interpolate(sql, bindings));
}

std::optional<Row> MySQLConnection::select_one(const std::string &sql,
                                                const std::vector<Value> &bindings) {
    auto rows = select(sql, bindings);
    if (rows.empty()) return std::nullopt;
    return std::move(rows[0]);
}

int64_t MySQLConnection::insert(const std::string &sql,
                                 const std::vector<Value> &bindings) {
    impl_->run_no_result(interpolate(sql, bindings));
    return impl_->last_insert_id;
}

bool MySQLConnection::exists(const std::string &sql,
                              const std::vector<Value> &bindings) {
    return select_one(sql, bindings).has_value();
}

void MySQLConnection::transaction(std::function<void()> fn) {
    impl_->run_no_result("START TRANSACTION");
    try {
        fn();
        impl_->run_no_result("COMMIT");
    } catch (...) {
        try { impl_->run_no_result("ROLLBACK"); } catch (...) {}
        throw;
    }
}

} // namespace caramel::db
