#include <caramel/config.hpp>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace caramel {

// ---- Value accessors -------------------------------------------------------

bool Config::Value::as_bool(bool default_val) const {
    if (auto *v = std::get_if<bool>(&data))
        return *v;
    if (auto *v = std::get_if<int64_t>(&data))
        return *v != 0;
    if (auto *v = std::get_if<std::string>(&data))
        return *v == "true" || *v == "1" || *v == "yes";
    return default_val;
}
int64_t Config::Value::as_int(int64_t default_val) const {
    if (auto *v = std::get_if<int64_t>(&data))
        return *v;
    if (auto *v = std::get_if<double>(&data))
        return static_cast<int64_t>(*v);
    if (auto *v = std::get_if<bool>(&data))
        return *v ? 1 : 0;
    if (auto *v = std::get_if<std::string>(&data)) {
        int64_t out{};
        if (auto [p, ec] = std::from_chars(v->data(), v->data() + v->size(), out);
            ec == std::errc{})
            return out;
    }
    return default_val;
}
double Config::Value::as_double(double default_val) const {
    if (auto *v = std::get_if<double>(&data))
        return *v;
    if (auto *v = std::get_if<int64_t>(&data))
        return static_cast<double>(*v);
    if (auto *v = std::get_if<bool>(&data))
        return *v ? 1.0 : 0.0;
    if (auto *v = std::get_if<std::string>(&data)) {
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
        double out{};
        if (auto [p, ec] = std::from_chars(v->data(), v->data() + v->size(), out);
            ec == std::errc{})
            return out;
#else
        try {
            std::size_t pos = 0;
            double out = std::stod(*v, &pos);
            if (pos == v->size()) return out;
        } catch (...) {}
#endif
    }
    return default_val;
}
std::string Config::Value::as_string(std::string default_val) const {
    if (auto *v = std::get_if<std::string>(&data))
        return *v;
    if (auto *v = std::get_if<bool>(&data))
        return *v ? "true" : "false";
    if (auto *v = std::get_if<int64_t>(&data))
        return std::to_string(*v);
    if (auto *v = std::get_if<double>(&data))
        return std::to_string(*v);
    if (std::holds_alternative<std::nullptr_t>(data))
        return "";
    return default_val;
}
const Config::Array &Config::Value::as_array() const {
    if (auto *v = std::get_if<Array>(&data))
        return *v;
    throw ConfigError("Config value is not an array");
}
const Config::Map &Config::Value::as_map() const {
    if (auto *v = std::get_if<Map>(&data))
        return *v;
    throw ConfigError("Config value is not a map");
}

// ---- Dot-notation lookup ---------------------------------------------------

const Config::Value *Config::lookup(std::string_view key) const {
    const Map *node = &root_;
    while (!key.empty()) {
        auto dot = key.find('.');
        std::string_view segment = dot == std::string_view::npos ? key : key.substr(0, dot);
        auto it = node->find(segment);
        if (it == node->end())
            return nullptr;
        key = dot == std::string_view::npos ? std::string_view{} : key.substr(dot + 1);
        if (key.empty())
            return &it->second;
        if (!it->second.is_map())
            return nullptr;
        node = &std::get<Map>(it->second.data);
    }
    return nullptr;
}

Config::Value *Config::lookup_or_create(std::string_view key) {
    Map *node = &root_;
    while (!key.empty()) {
        auto dot = key.find('.');
        std::string segment(dot == std::string_view::npos ? key : key.substr(0, dot));
        key = dot == std::string_view::npos ? std::string_view{} : key.substr(dot + 1);
        auto &child = (*node)[segment];
        if (key.empty())
            return &child;
        if (!child.is_map())
            child = Value{Map{}};
        node = &std::get<Map>(child.data);
    }
    return nullptr;
}

// ---- Public interface -------------------------------------------------------

Config::Value Config::get(std::string_view key, Value default_val) const {
    if (const auto *v = lookup(key))
        return *v;
    return default_val;
}
std::string Config::string(std::string_view key, std::string default_val) const {
    return get(key, Value{default_val}).as_string(std::move(default_val));
}
int64_t Config::integer(std::string_view key, int64_t default_val) const {
    return get(key, Value{default_val}).as_int(default_val);
}
double Config::number(std::string_view key, double default_val) const {
    return get(key, Value{default_val}).as_double(default_val);
}
bool Config::boolean(std::string_view key, bool default_val) const {
    return get(key, Value{default_val}).as_bool(default_val);
}
void Config::set(std::string_view key, Value value) {
    if (auto *slot = lookup_or_create(key))
        *slot = std::move(value);
}
bool Config::has(std::string_view key) const { return lookup(key) != nullptr; }

// ---- .env parser -----------------------------------------------------------

static std::string env_unquote(std::string_view val) {
    if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
        std::string out;
        out.reserve(val.size() - 2);
        for (std::size_t i = 1; i + 1 < val.size(); ++i) {
            if (val[i] == '\\' && i + 2 < val.size()) {
                switch (val[i + 1]) {
                case 'n':
                    out += '\n';
                    ++i;
                    break;
                case 't':
                    out += '\t';
                    ++i;
                    break;
                case '"':
                    out += '"';
                    ++i;
                    break;
                case '\\':
                    out += '\\';
                    ++i;
                    break;
                default:
                    out += val[i];
                }
            } else {
                out += val[i];
            }
        }
        return out;
    }
    if (val.size() >= 2 && val.front() == '\'' && val.back() == '\'')
        return std::string(val.substr(1, val.size() - 2));
    // Strip inline comment for unquoted values
    std::string s(val);
    if (auto pos = s.find(" #"); pos != std::string::npos)
        s.erase(pos);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    return s;
}

void Config::load_env(const std::filesystem::path &path) {
    std::ifstream file(path);
    if (!file)
        throw ConfigError("Cannot open .env file: " + path.string());
    std::string line;
    while (std::getline(file, line)) {
        // Strip \r
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        // Skip blank and comment lines
        std::string_view sv(line);
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t'))
            sv.remove_prefix(1);
        if (sv.empty() || sv.front() == '#')
            continue;
        // KEY=VALUE
        auto eq = sv.find('=');
        if (eq == std::string_view::npos)
            continue;
        std::string key(sv.substr(0, eq));
        // Trim key
        while (!key.empty() && key.back() == ' ')
            key.pop_back();
        std::string_view val = sv.substr(eq + 1);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t'))
            val.remove_prefix(1);
        // Store under "env.KEY" prefix
        root_[key] = Value{env_unquote(val)};
    }
}

// ---- Minimal JSON parser ---------------------------------------------------

namespace {
struct JsonParser {
    std::string_view src;
    std::size_t pos = 0;
    int line = 1;
    char peek() const { return pos < src.size() ? src[pos] : '\0'; }
    char advance() {
        char c = src[pos++];
        if (c == '\n')
            ++line;
        return c;
    }
    void skip_ws() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' ||
                                    src[pos] == '\n')) {
            if (src[pos] == '\n')
                ++line;
            ++pos;
        }
    }
    void expect(char c) {
        skip_ws();
        if (peek() != c)
            throw ConfigError("JSON parse error at line " + std::to_string(line) +
                              ": expected '" + c + "' got '" + peek() + "'");
        advance();
    }
    std::string parse_string() {
        expect('"');
        std::string out;
        while (pos < src.size()) {
            char c = advance();
            if (c == '"')
                return out;
            if (c == '\\') {
                char e = advance();
                switch (e) {
                case '"':
                    out += '"';
                    break;
                case '\\':
                    out += '\\';
                    break;
                case '/':
                    out += '/';
                    break;
                case 'n':
                    out += '\n';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 't':
                    out += '\t';
                    break;
                default:
                    out += '\\';
                    out += e;
                }
            } else {
                out += c;
            }
        }
        throw ConfigError("JSON parse error: unterminated string");
    }
    Config::Value parse_value() {
        skip_ws();
        char c = peek();
        if (c == '"')
            return Config::Value{parse_string()};
        if (c == '{')
            return Config::Value{parse_object()};
        if (c == '[')
            return Config::Value{parse_array()};
        if (c == 't') {
            for (char x : {'t', 'r', 'u', 'e'})
                expect(x);
            return Config::Value{true};
        }
        if (c == 'f') {
            for (char x : {'f', 'a', 'l', 's', 'e'})
                expect(x);
            return Config::Value{false};
        }
        if (c == 'n') {
            for (char x : {'n', 'u', 'l', 'l'})
                expect(x);
            return Config::Value{nullptr};
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            auto start = pos;
            bool is_float = false;
            if (peek() == '-')
                advance();
            while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                advance();
            if (pos < src.size() && src[pos] == '.') {
                is_float = true;
                advance();
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    advance();
            }
            if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
                is_float = true;
                advance();
                if (pos < src.size() && (src[pos] == '+' || src[pos] == '-'))
                    advance();
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    advance();
            }
            std::string_view tok = src.substr(start, pos - start);
            if (is_float) {
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
                double v{};
                if (auto [p, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v);
                    ec == std::errc{})
                    return Config::Value{v};
#else
                try {
                    std::string s(tok);
                    std::size_t pos = 0;
                    double v = std::stod(s, &pos);
                    if (pos == s.size()) return Config::Value{v};
                } catch (...) {}
#endif
            } else {
                int64_t v{};
                if (auto [p, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v);
                    ec == std::errc{})
                    return Config::Value{v};
            }
        }
        throw ConfigError("JSON parse error at line " + std::to_string(line) +
                          ": unexpected character '" + c + "'");
    }
    Config::Map parse_object() {
        expect('{');
        Config::Map result;
        skip_ws();
        if (peek() == '}') {
            advance();
            return result;
        }
        while (true) {
            skip_ws();
            auto key = parse_string();
            skip_ws();
            expect(':');
            result[std::move(key)] = parse_value();
            skip_ws();
            if (peek() == '}') {
                advance();
                return result;
            }
            expect(',');
        }
    }
    Config::Array parse_array() {
        expect('[');
        Config::Array result;
        skip_ws();
        if (peek() == ']') {
            advance();
            return result;
        }
        while (true) {
            result.push_back(parse_value());
            skip_ws();
            if (peek() == ']') {
                advance();
                return result;
            }
            expect(',');
        }
    }
};
} // namespace

Config::Value Config::json_parse(std::string_view text) {
    JsonParser parser{text, 0, 1};
    auto value = parser.parse_value();
    parser.skip_ws();
    if (parser.pos != text.size())
        throw ConfigError("JSON parse error: trailing content after value");
    return value;
}

static void merge_value(Config::Map &root, const std::string &prefix, const Config::Value &value) {
    if (value.is_map()) {
        for (const auto &[k, v] : std::get<Config::Map>(value.data)) {
            std::string key = prefix.empty() ? k : prefix + '.' + k;
            merge_value(root, key, v);
        }
    } else {
        // Flatten: split prefix on '.' and create intermediate maps.
        Config::Map *node = &root;
        std::string_view rem(prefix);
        while (true) {
            auto dot = rem.find('.');
            std::string seg(dot == std::string_view::npos ? rem : rem.substr(0, dot));
            rem = dot == std::string_view::npos ? std::string_view{} : rem.substr(dot + 1);
            if (rem.empty()) {
                (*node)[seg] = value;
                break;
            }
            auto &child = (*node)[seg];
            if (!child.is_map())
                child = Config::Value{Config::Map{}};
            node = &std::get<Config::Map>(child.data);
        }
    }
}

void Config::load_json(std::string_view text, std::string_view prefix) {
    auto value = json_parse(text);
    if (!value.is_map() && prefix.empty())
        throw ConfigError("Top-level JSON config must be an object when no prefix is given");
    merge_value(root_, std::string(prefix), value);
}

void Config::load_file(const std::filesystem::path &path, std::optional<std::string> prefix) {
    std::ifstream file(path);
    if (!file)
        throw ConfigError("Cannot open config file: " + path.string());
    std::ostringstream ss;
    ss << file.rdbuf();
    std::string pfx = prefix.value_or(path.stem().string());
    load_json(ss.str(), pfx);
}

// ---- Serialization -----------------------------------------------------------

namespace {
// JSON-escape a UTF-8 string.
static std::string json_escape(const std::string &s) {
    std::ostringstream out;
    for (unsigned char c : s) {
        if (c == '"')       out << "\\\"";
        else if (c == '\\') out << "\\\\";
        else if (c == '\n') out << "\\n";
        else if (c == '\r') out << "\\r";
        else if (c == '\t') out << "\\t";
        else if (c < 0x20)  out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << int(c);
        else                out << char(c);
    }
    return out.str();
}
static void value_to_json(const Config::Value &val, std::ostringstream &out);
static void map_to_json(const Config::Map &m, std::ostringstream &out) {
    out << '{';
    bool first = true;
    for (const auto &[k, v] : m) {
        if (!first) out << ',';
        first = false;
        out << '"' << json_escape(k) << "\":";
        value_to_json(v, out);
    }
    out << '}';
}
static void value_to_json(const Config::Value &val, std::ostringstream &out) {
    std::visit([&](const auto &v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::nullptr_t>) {
            out << "null";
        } else if constexpr (std::is_same_v<T, bool>) {
            out << (v ? "true" : "false");
        } else if constexpr (std::is_same_v<T, int64_t>) {
            out << v;
        } else if constexpr (std::is_same_v<T, double>) {
            // Emit enough precision to round-trip.
            char buf[64];
            auto [p, ec] = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::general, 17);
            out.write(buf, p - buf);
        } else if constexpr (std::is_same_v<T, std::string>) {
            out << '"' << json_escape(v) << '"';
        } else if constexpr (std::is_same_v<T, Config::Array>) {
            out << '[';
            bool first = true;
            for (const auto &elem : v) {
                if (!first) out << ',';
                first = false;
                value_to_json(elem, out);
            }
            out << ']';
        } else if constexpr (std::is_same_v<T, Config::Map>) {
            map_to_json(v, out);
        }
    }, val.data);
}
} // namespace

std::string Config::to_json() const {
    std::ostringstream out;
    map_to_json(root_, out);
    return out.str();
}

void Config::save_cache(const std::filesystem::path &path) const {
    std::filesystem::create_directories(path.parent_path());
    // Write atomically via temp file.
    auto tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f)
            throw ConfigError("Cannot write config cache: " + path.string());
        f << to_json();
    }
    std::filesystem::rename(tmp, path);
}

void Config::load_cache(const std::filesystem::path &path) {
    std::ifstream f(path);
    if (!f)
        throw ConfigError("Cannot read config cache: " + path.string());
    std::ostringstream ss;
    ss << f.rdbuf();
    load_json(ss.str(), "");
}

} // namespace caramel
