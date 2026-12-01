/// PostgreSQL Frontend/Backend Protocol v3.0 implementation.
/// Reference: https://www.postgresql.org/docs/current/protocol.html
#include <caramel/database/drivers/pgsql.hpp>
#include <caramel/database/row.hpp>

#include <openssl/evp.h>
#include <openssl/md5.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <format>
#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel::db {

class PgError : public DatabaseError {
  public:
    using DatabaseError::DatabaseError;
};

// ---------------------------------------------------------------------------
// Low-level I/O
// ---------------------------------------------------------------------------
static void send_all(int fd, const uint8_t *data, size_t len) {
    while (len > 0) {
        ssize_t n = ::write(fd, data, len);
        if (n <= 0) throw PgError("PostgreSQL: write failed");
        data += n; len -= static_cast<size_t>(n);
    }
}
static void recv_all(int fd, uint8_t *buf, size_t len) {
    while (len > 0) {
        ssize_t n = ::read(fd, buf, len);
        if (n <= 0) throw PgError("PostgreSQL: read failed or connection closed");
        buf += n; len -= static_cast<size_t>(n);
    }
}

// ---------------------------------------------------------------------------
// Message builder (big-endian)
// ---------------------------------------------------------------------------
struct PgBuilder {
    std::vector<uint8_t> data;

    void put_u8(uint8_t v) { data.push_back(v); }
    void put_be16(uint16_t v) {
        data.push_back((v >> 8) & 0xFF);
        data.push_back(v & 0xFF);
    }
    void put_be32(uint32_t v) {
        data.push_back((v >> 24) & 0xFF);
        data.push_back((v >> 16) & 0xFF);
        data.push_back((v >>  8) & 0xFF);
        data.push_back(v & 0xFF);
    }
    void put_str(const std::string &s) {
        data.insert(data.end(), s.begin(), s.end());
    }
    void put_cstr(const std::string &s) { put_str(s); data.push_back(0); }
    void put_zeros(size_t n) { data.insert(data.end(), n, 0); }

    // Finalize a typed message: type byte + 4-byte length (includes itself) + body
    static std::vector<uint8_t> make_typed(uint8_t type, const std::vector<uint8_t> &body) {
        std::vector<uint8_t> msg;
        msg.push_back(type);
        uint32_t len = static_cast<uint32_t>(body.size()) + 4;
        msg.push_back((len >> 24) & 0xFF);
        msg.push_back((len >> 16) & 0xFF);
        msg.push_back((len >>  8) & 0xFF);
        msg.push_back(len & 0xFF);
        msg.insert(msg.end(), body.begin(), body.end());
        return msg;
    }
    // StartupMessage has no type byte
    static std::vector<uint8_t> make_startup(const std::vector<uint8_t> &body) {
        std::vector<uint8_t> msg;
        uint32_t len = static_cast<uint32_t>(body.size()) + 4;
        msg.push_back((len >> 24) & 0xFF);
        msg.push_back((len >> 16) & 0xFF);
        msg.push_back((len >>  8) & 0xFF);
        msg.push_back(len & 0xFF);
        msg.insert(msg.end(), body.begin(), body.end());
        return msg;
    }
};

// ---------------------------------------------------------------------------
// Message reader (big-endian)
// ---------------------------------------------------------------------------
struct PgReader {
    const uint8_t *cur;
    const uint8_t *end;

    explicit PgReader(const std::vector<uint8_t> &v)
        : cur(v.data()), end(v.data() + v.size()) {}

    bool empty() const noexcept { return cur >= end; }
    size_t remaining() const noexcept { return static_cast<size_t>(end - cur); }

    uint8_t read_u8() {
        if (empty()) throw PgError("PostgreSQL: unexpected end of message");
        return *cur++;
    }
    int16_t read_be16() {
        uint16_t v = static_cast<uint16_t>(read_u8()) << 8;
        v |= read_u8();
        return static_cast<int16_t>(v);
    }
    int32_t read_be32() {
        uint32_t v = static_cast<uint32_t>(read_u8()) << 24;
        v |= static_cast<uint32_t>(read_u8()) << 16;
        v |= static_cast<uint32_t>(read_u8()) << 8;
        v |= read_u8();
        return static_cast<int32_t>(v);
    }
    std::string read_cstr() {
        const uint8_t *s = cur;
        while (cur < end && *cur != 0) ++cur;
        std::string r(reinterpret_cast<const char *>(s),
                      static_cast<size_t>(cur - s));
        if (cur < end) ++cur;
        return r;
    }
    std::string read_bytes(size_t n) {
        if (remaining() < n) throw PgError("PostgreSQL: message too short");
        std::string r(reinterpret_cast<const char *>(cur), n);
        cur += n;
        return r;
    }
};

// ---------------------------------------------------------------------------
// MD5 auth helpers
// ---------------------------------------------------------------------------
static std::string md5_hex(const void *data, size_t len) {
    uint8_t digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    EVP_Digest(data, len, digest, &digest_len, EVP_md5(), nullptr);
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < digest_len; ++i)
        oss << std::setw(2) << static_cast<unsigned>(digest[i]);
    return oss.str();
}

static std::string pg_md5_response(const std::string &user,
                                   const std::string &password,
                                   const uint8_t salt[4]) {
    // md5( md5(password + user) + salt )
    std::string inner = password + user;
    std::string inner_hash = md5_hex(inner.data(), inner.size());
    std::string outer = inner_hash + std::string(reinterpret_cast<const char *>(salt), 4);
    return "md5" + md5_hex(outer.data(), outer.size());
}

// ---------------------------------------------------------------------------
// Message I/O
// ---------------------------------------------------------------------------
struct PgMessage {
    uint8_t type{0};
    std::vector<uint8_t> body;
};

static PgMessage recv_msg(int fd) {
    uint8_t hdr[5];
    recv_all(fd, hdr, 5);
    uint8_t type = hdr[0];
    uint32_t len = (static_cast<uint32_t>(hdr[1]) << 24)
                 | (static_cast<uint32_t>(hdr[2]) << 16)
                 | (static_cast<uint32_t>(hdr[3]) <<  8)
                 |  static_cast<uint32_t>(hdr[4]);
    if (len < 4) throw PgError("PostgreSQL: message length < 4");
    size_t body_len = len - 4;
    std::vector<uint8_t> body(body_len);
    if (body_len > 0)
        recv_all(fd, body.data(), body_len);
    return {type, std::move(body)};
}

static void send_msg(int fd, const std::vector<uint8_t> &msg) {
    send_all(fd, msg.data(), msg.size());
}

// ---------------------------------------------------------------------------
// Value interpolation for PostgreSQL (uses $1,$2,… rewritten as literals)
// ---------------------------------------------------------------------------
static std::string escape_pg_string(const std::string &s) {
    std::string out;
    out += '\'';
    for (char c : s) {
        if (c == '\'') out += "''";
        else           out += c;
    }
    out += '\'';
    return out;
}

// Interpolate bindings into SQL, handling both ? (sequential) and $N (positional) placeholders.
// Values are rendered as SQL literals (safe escaping applied).
static std::string interpolate_pg(const std::string &sql,
                                   const std::vector<Value> &bindings) {
    if (bindings.empty()) return sql;

    auto render_value = [](const Value &v, std::string &out) {
        if (std::holds_alternative<std::nullptr_t>(v)) {
            out += "NULL";
        } else if (auto *p = std::get_if<int64_t>(&v)) {
            out += std::to_string(*p);
        } else if (auto *p = std::get_if<double>(&v)) {
            out += std::to_string(*p);
        } else if (auto *p = std::get_if<std::string>(&v)) {
            out += escape_pg_string(*p);
        } else if (auto *p = std::get_if<std::vector<uint8_t>>(&v)) {
            out += "'\\x";
            static const char hex[] = "0123456789abcdef";
            for (uint8_t b : *p) {
                out += hex[b >> 4];
                out += hex[b & 0xF];
            }
            out += '\'';
        }
    };

    std::string result;
    result.reserve(sql.size());
    size_t qi = 0; // sequential ? index
    for (size_t i = 0; i < sql.size(); ++i) {
        // $N positional placeholder
        if (sql[i] == '$' && i + 1 < sql.size() && std::isdigit(sql[i + 1])) {
            size_t j = i + 1;
            while (j < sql.size() && std::isdigit(sql[j])) ++j;
            int idx = std::stoi(sql.substr(i + 1, j - i - 1)) - 1; // 0-based
            if (idx >= 0 && static_cast<size_t>(idx) < bindings.size()) {
                render_value(bindings[static_cast<size_t>(idx)], result);
                i = j - 1;
            } else {
                result += sql[i];
            }
        // ? sequential placeholder
        } else if (sql[i] == '?' && qi < bindings.size()) {
            render_value(bindings[qi++], result);
        } else {
            result += sql[i];
        }
    }
    return result;
}

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------
struct PgConnection::Impl {
    int     fd = -1;
    int64_t last_insert_id = 0;

    explicit Impl(const PgConfig &cfg) { connect(cfg); }
    ~Impl() { if (fd >= 0) ::close(fd); }

    void connect(const PgConfig &cfg) {
        addrinfo hints{};
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo *res = nullptr;
        std::string port_str = std::to_string(cfg.port);
        int rc = ::getaddrinfo(cfg.host.c_str(), port_str.c_str(), &hints, &res);
        if (rc != 0)
            throw PgError("PostgreSQL: cannot resolve host '" + cfg.host + "': " +
                          ::gai_strerror(rc));
        for (addrinfo *a = res; a != nullptr; a = a->ai_next) {
            fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (fd < 0) continue;
            if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
            ::close(fd); fd = -1;
        }
        ::freeaddrinfo(res);
        if (fd < 0)
            throw PgError("PostgreSQL: cannot connect to " + cfg.host + ":" + port_str);

        startup(cfg);
    }

    void startup(const PgConfig &cfg) {
        // Build StartupMessage (protocol 3.0)
        PgBuilder b;
        b.put_be32(0x00030000); // protocol version 3.0
        b.put_cstr("user");
        b.put_cstr(cfg.username);
        if (!cfg.database.empty()) {
            b.put_cstr("database");
            b.put_cstr(cfg.database);
        }
        b.put_u8(0); // terminator
        auto msg = PgBuilder::make_startup(b.data);
        send_msg(fd, msg);

        // Auth loop
        while (true) {
            PgMessage m = recv_msg(fd);
            if (m.type == 'R') {
                PgReader r(m.body);
                int32_t auth_type = r.read_be32();
                if (auth_type == 0) break; // AuthenticationOk
                if (auth_type == 3) {
                    // CleartextPassword
                    PgBuilder pb;
                    pb.put_cstr(cfg.password);
                    send_msg(fd, PgBuilder::make_typed('p', pb.data));
                } else if (auth_type == 5) {
                    // MD5Password
                    uint8_t salt[4];
                    if (m.body.size() < 8) throw PgError("PostgreSQL: MD5 auth missing salt");
                    std::memcpy(salt, m.body.data() + 4, 4);
                    std::string resp = pg_md5_response(cfg.username, cfg.password, salt);
                    PgBuilder pb;
                    pb.put_cstr(resp);
                    send_msg(fd, PgBuilder::make_typed('p', pb.data));
                } else {
                    throw PgError(std::format("PostgreSQL: unsupported auth type {}", auth_type));
                }
            } else if (m.type == 'E') {
                throw PgError("PostgreSQL: " + parse_error(m.body));
            } else if (m.type == 'S') {
                // ParameterStatus — ignore
            } else if (m.type == 'K') {
                // BackendKeyData — ignore
            } else if (m.type == 'Z') {
                // ReadyForQuery — startup complete
                break;
            } else {
                // skip unknown
            }
        }

        // Drain remaining startup messages until ReadyForQuery
        drain_until_ready();
    }

    void drain_until_ready() {
        // May already be ready; loop until 'Z'
        while (true) {
            PgMessage m = recv_msg(fd);
            if (m.type == 'Z') break;
            if (m.type == 'E') throw PgError("PostgreSQL: " + parse_error(m.body));
        }
    }

    std::string parse_error(const std::vector<uint8_t> &body) {
        // Error fields: type byte (char) + null-terminated string
        PgReader r(body);
        std::string msg;
        while (!r.empty()) {
            uint8_t ft = r.read_u8();
            if (ft == 0) break;
            std::string s = r.read_cstr();
            if (ft == 'M') msg = s;
        }
        return msg;
    }

    struct QueryResult {
        std::vector<Row> rows;
        int64_t last_oid = 0;
    };

    QueryResult run_query(const std::string &sql) {
        PgBuilder b;
        b.put_cstr(sql);
        send_msg(fd, PgBuilder::make_typed('Q', b.data));

        QueryResult result;
        std::vector<std::string> col_names;
        bool in_rows = false;

        while (true) {
            PgMessage m = recv_msg(fd);
            switch (m.type) {
            case 'T': { // RowDescription
                PgReader r(m.body);
                int16_t ncols = r.read_be16();
                col_names.clear();
                for (int16_t i = 0; i < ncols; ++i) {
                    std::string name = r.read_cstr();
                    col_names.push_back(std::move(name));
                    r.read_be32(); // table OID
                    r.read_be16(); // col attr
                    r.read_be32(); // type OID
                    r.read_be16(); // type size
                    r.read_be32(); // type modifier
                    r.read_be16(); // format code
                }
                in_rows = true;
                break;
            }
            case 'D': { // DataRow
                PgReader r(m.body);
                int16_t ncols = r.read_be16();
                std::vector<Value> vals;
                vals.reserve(static_cast<size_t>(ncols));
                for (int16_t i = 0; i < ncols; ++i) {
                    int32_t len = r.read_be32();
                    if (len == -1) {
                        vals.emplace_back(nullptr);
                    } else {
                        std::string s = r.read_bytes(static_cast<size_t>(len));
                        vals.emplace_back(std::move(s));
                    }
                }
                result.rows.emplace_back(col_names, std::move(vals));
                break;
            }
            case 'C': { // CommandComplete
                // tag e.g. "INSERT 0 1" or "SELECT 2"
                PgReader r(m.body);
                std::string tag = r.read_cstr();
                // Extract OID for INSERT
                if (tag.rfind("INSERT", 0) == 0) {
                    // INSERT <oid> <rows>
                    size_t sp1 = tag.find(' ');
                    if (sp1 != std::string::npos) {
                        size_t sp2 = tag.find(' ', sp1 + 1);
                        std::string oid_str = (sp2 != std::string::npos)
                            ? tag.substr(sp1 + 1, sp2 - sp1 - 1)
                            : tag.substr(sp1 + 1);
                        try { result.last_oid = std::stoll(oid_str); } catch (...) {}
                    }
                }
                in_rows = false;
                break;
            }
            case 'Z': // ReadyForQuery
                return result;
            case 'E': // ErrorResponse
                {
                    std::string err = parse_error(m.body);
                    // drain until ready
                    while (true) {
                        PgMessage z = recv_msg(fd);
                        if (z.type == 'Z') break;
                    }
                    throw PgError("PostgreSQL: " + err);
                }
            case 'S': // ParameterStatus — ignore
            case 'N': // NoticeResponse — ignore
                break;
            default:
                break;
            }
            (void)in_rows;
        }
        return result;
    }
};

// ---------------------------------------------------------------------------
// PgConnection public API
// ---------------------------------------------------------------------------
PgConnection::PgConnection(PgConfig cfg)
    : impl_(std::make_unique<Impl>(std::move(cfg))) {}
PgConnection::~PgConnection() = default;
PgConnection::PgConnection(PgConnection &&) noexcept = default;
PgConnection &PgConnection::operator=(PgConnection &&) noexcept = default;

void PgConnection::execute(const std::string &sql, const std::vector<Value> &bindings) {
    impl_->run_query(interpolate_pg(sql, bindings));
}

std::vector<Row> PgConnection::select(const std::string &sql,
                                       const std::vector<Value> &bindings) {
    return impl_->run_query(interpolate_pg(sql, bindings)).rows;
}

std::optional<Row> PgConnection::select_one(const std::string &sql,
                                             const std::vector<Value> &bindings) {
    auto rows = select(sql, bindings);
    if (rows.empty()) return std::nullopt;
    return std::move(rows[0]);
}

int64_t PgConnection::insert(const std::string &sql, const std::vector<Value> &bindings) {
    // Append RETURNING to get the inserted id if possible
    std::string q = interpolate_pg(sql, bindings);
    // Try RETURNING id; fall back to last_oid
    std::string returning_sql = q + " RETURNING id";
    try {
        auto res = impl_->run_query(returning_sql);
        if (!res.rows.empty() && res.rows[0].size() > 0) {
            const auto &v = res.rows[0][std::size_t{0}];
            if (auto *p = std::get_if<std::string>(&v))
                return std::stoll(*p);
            if (auto *p = std::get_if<int64_t>(&v))
                return *p;
        }
    } catch (...) {
        // RETURNING not supported or no id column — run without it
        auto res = impl_->run_query(q);
        return res.last_oid;
    }
    return 0;
}

bool PgConnection::exists(const std::string &sql, const std::vector<Value> &bindings) {
    return select_one(sql, bindings).has_value();
}

void PgConnection::transaction(std::function<void()> fn) {
    impl_->run_query("BEGIN");
    try {
        fn();
        impl_->run_query("COMMIT");
    } catch (...) {
        try { impl_->run_query("ROLLBACK"); } catch (...) {}
        throw;
    }
}

} // namespace caramel::db
