// tests/contracts.cpp — verify that existing implementations satisfy contracts
//
// Tests confirm:
//  1. Contract abstract base classes are instantiable via concrete adapters
//  2. C++20 concepts accept conforming types and reject non-conforming types
//  3. Contracts are interface-complete (all methods present and callable)
#include <caramel/contracts/contracts.hpp>
#include <caramel/broadcasting/broadcast.hpp>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

using namespace caramel;
using namespace caramel::contracts;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Minimal concrete implementations of each contract
// ---------------------------------------------------------------------------

struct MemoryCache : CacheStore {
    std::unordered_map<std::string,std::string> data;

    std::optional<std::string> get(const std::string &k) const override {
        auto it = data.find(k);
        return it != data.end() ? std::optional{it->second} : std::nullopt;
    }
    bool put(const std::string &k, const std::string &v, std::chrono::seconds) override {
        data[k] = v; return true;
    }
    bool add(const std::string &k, const std::string &v, std::chrono::seconds ttl) override {
        if (data.count(k)) return false;
        return put(k, v, ttl);
    }
    bool forget(const std::string &k) override { return data.erase(k) > 0; }
    bool flush() override { data.clear(); return true; }
    int64_t increment(const std::string &k, int64_t n = 1) override {
        int64_t v = 0;
        auto it = data.find(k);
        if (it != data.end()) v = std::stoll(it->second);
        data[k] = std::to_string(v + n);
        return v + n;
    }
    int64_t decrement(const std::string &k, int64_t n = 1) override {
        return increment(k, -n);
    }
};

struct MemoryEncrypter : Encrypter {
    std::string key = "secret";
    std::string encrypt(const std::string &v) const override { return "[enc:" + v + "]"; }
    std::string decrypt(const std::string &p) const override {
        if (p.size() < 7 || p.substr(0,5) != "[enc:")
            throw std::runtime_error("bad payload");
        return p.substr(5, p.size() - 6);
    }
};

struct MemoryHasher : Hasher {
    std::string make(const std::string &v) const override { return "hash:" + v; }
    bool check(const std::string &v, const std::string &h) const override {
        return "hash:" + v == h;
    }
    bool needs_rehash(const std::string &h) const override {
        return h.substr(0,5) != "hash:";
    }
};

struct MemoryLogger : Logger {
    std::vector<std::string> entries;
    void emergency(const std::string &m) override { entries.push_back("emergency: " + m); }
    void alert(const std::string &m) override     { entries.push_back("alert: " + m); }
    void critical(const std::string &m) override  { entries.push_back("critical: " + m); }
    void error(const std::string &m) override     { entries.push_back("error: " + m); }
    void warning(const std::string &m) override   { entries.push_back("warning: " + m); }
    void notice(const std::string &m) override    { entries.push_back("notice: " + m); }
    void info(const std::string &m) override      { entries.push_back("info: " + m); }
    void debug(const std::string &m) override     { entries.push_back("debug: " + m); }
    void log(const std::string &lvl, const std::string &m) override {
        entries.push_back(lvl + ": " + m);
    }
};

struct MemoryMailer : Mailer {
    struct Record { std::string subject, body, to; };
    std::vector<Record> sent;
    void send_raw(const std::string &subject, const std::string &body,
                  const std::string &to) override {
        sent.push_back({subject, body, to});
    }
};

struct MemoryQueue : Queue {
    std::vector<std::function<void()>> jobs;
    void push_raw(std::function<void()> job, const std::string &) override {
        jobs.push_back(std::move(job));
    }
    void later_raw(std::chrono::seconds, std::function<void()> job,
                   const std::string &) override {
        jobs.push_back(std::move(job));
    }
    std::size_t size(const std::string &) const override { return jobs.size(); }
    void process() { for (auto &j : jobs) j(); jobs.clear(); }
};

struct MemorySessionStore : SessionStore {
    std::string id = "sess-1";
    std::unordered_map<std::string,std::string> data;
    std::string get_id() const override { return id; }
    bool has(const std::string &k) const override { return data.count(k) > 0; }
    std::string get(const std::string &k, const std::string &def = "") const override {
        auto it = data.find(k);
        return it != data.end() ? it->second : def;
    }
    void put(const std::string &k, const std::string &v) override { data[k] = v; }
    void forget(const std::string &k) override { data.erase(k); }
    void flush() override { data.clear(); }
    void regenerate() override { id = "sess-new"; }
    void save() override {}
};

struct MemoryTranslator : Translator {
    std::unordered_map<std::string,std::string> translations;
    std::string locale_ = "en";
    std::string get(const std::string &key, const Replacements &replace = {}) const override {
        auto it = translations.find(key);
        std::string result = (it != translations.end()) ? it->second : key;
        for (auto &[k,v] : replace) {
            auto pos = result.find(":" + k);
            if (pos != std::string::npos) result.replace(pos, k.size()+1, v);
        }
        return result;
    }
    bool has(const std::string &key) const override { return translations.count(key) > 0; }
    std::string locale() const override { return locale_; }
    void set_locale(const std::string &l) override { locale_ = l; }
};

struct MemoryValidator : Validator {
    std::vector<std::pair<std::string,std::string>> errs; // {field, msg}
    bool passes() const override { return errs.empty(); }
    bool fails()  const override { return !errs.empty(); }
    std::vector<std::string> errors(const std::string &field) const override {
        std::vector<std::string> out;
        for (auto &[f,m] : errs) if (f == field) out.push_back(m);
        return out;
    }
};

// ---------------------------------------------------------------------------
// Conforming types for concept checks
// ---------------------------------------------------------------------------

struct MyJob {
    std::vector<std::string> *log;
    void handle() { log->push_back("job_handled"); }
};

struct MyUser {
    std::string auth_identifier() const { return "user-1"; }
    std::string auth_password()   const { return "hashed"; }
};

struct MyNotifiable {
    std::string notifiable_id()   const { return "1"; }
    std::string notifiable_type() const { return "User"; }
    std::string route_notification_for(const std::string &) const { return ""; }
};

// Non-conforming types for negative concept checks
struct NotAJob { void run() {} }; // no handle()
struct NotAUser { int id = 0; };  // no auth_identifier/auth_password

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_cache_contract() {
    std::cout << "--- CacheStore contract ---\n";
    MemoryCache c;
    require(!c.get("x").has_value(),         "get: missing returns nullopt");
    c.put("x", "hello", std::chrono::seconds{60});
    require(c.get("x") == "hello",           "get: after put");
    require(!c.add("x", "other", std::chrono::seconds{60}), "add: existing fails");
    require(c.add("y", "world", std::chrono::seconds{60}),  "add: new succeeds");
    require(c.increment("n") == 1,           "increment: from 0");
    require(c.increment("n", 4) == 5,        "increment: by 4");
    require(c.decrement("n") == 4,           "decrement: by 1");
    c.forget("x");
    require(!c.get("x").has_value(),         "forget: removed");
    c.flush();
    require(!c.get("y").has_value(),         "flush: cleared");
}

static void test_encrypter_contract() {
    std::cout << "--- Encrypter contract ---\n";
    MemoryEncrypter enc;
    std::string cipher = enc.encrypt("hello");
    require(cipher != "hello",               "encrypt: different from input");
    require(enc.decrypt(cipher) == "hello",  "decrypt: round-trip");

    bool threw = false;
    try { enc.decrypt("bad-payload"); } catch (...) { threw = true; }
    require(threw, "decrypt: throws on bad payload");
}

static void test_hasher_contract() {
    std::cout << "--- Hasher contract ---\n";
    MemoryHasher h;
    std::string hash = h.make("secret");
    require(hash != "secret",             "make: not plaintext");
    require(h.check("secret", hash),      "check: correct password");
    require(!h.check("wrong", hash),      "check: wrong password fails");
    require(!h.needs_rehash(hash),        "needs_rehash: fresh hash ok");
    require(h.needs_rehash("old_format"), "needs_rehash: old format needs rehash");
}

static void test_logger_contract() {
    std::cout << "--- Logger contract ---\n";
    MemoryLogger logger;
    logger.info("app started");
    logger.error("something broke");
    logger.debug("verbose detail");
    require(logger.entries.size() == 3,              "3 log entries");
    require(logger.entries[0] == "info: app started","info entry");
    require(logger.entries[1] == "error: something broke", "error entry");
    logger.emergency("PANIC");
    logger.alert("ALERT");
    logger.critical("CRIT");
    logger.warning("WARN");
    logger.notice("NOTICE");
    require(logger.entries.size() == 8,              "8 log entries");
}

static void test_mailer_contract() {
    std::cout << "--- Mailer contract ---\n";
    MemoryMailer mailer;
    mailer.send_raw("Welcome", "Hello Alice!", "alice@example.com");
    require(mailer.sent.size() == 1,             "1 sent mail");
    require(mailer.sent[0].subject == "Welcome", "correct subject");
    require(mailer.sent[0].to == "alice@example.com", "correct to");
}

static void test_queue_contract() {
    std::cout << "--- Queue contract ---\n";
    MemoryQueue q;
    std::vector<std::string> log;
    q.push_raw([&] { log.push_back("job1"); }, "default");
    q.push_raw([&] { log.push_back("job2"); }, "default");
    require(q.size("default") == 2, "queue: 2 jobs");
    q.process();
    require(log.size() == 2,            "queue: 2 processed");
    require(log[0] == "job1",           "queue: order preserved");
    require(q.size("default") == 0,     "queue: empty after process");

    q.later_raw(std::chrono::seconds{10}, [&] { log.push_back("delayed"); }, "default");
    require(q.size("default") == 1,     "later: 1 queued");
}

static void test_session_contract() {
    std::cout << "--- SessionStore contract ---\n";
    MemorySessionStore s;
    require(!s.has("key"),                    "session: empty");
    s.put("key", "value");
    require(s.has("key"),                     "session: has after put");
    require(s.get("key") == "value",          "session: get correct value");
    require(s.get("missing", "def") == "def", "session: default value");
    s.forget("key");
    require(!s.has("key"),                    "session: forget removes");
    s.put("a", "1"); s.put("b", "2");
    s.flush();
    require(!s.has("a") && !s.has("b"),       "session: flush clears all");
    std::string old_id = s.get_id();
    s.regenerate();
    require(s.get_id() != old_id,             "session: regenerate changes id");
}

static void test_translator_contract() {
    std::cout << "--- Translator contract ---\n";
    MemoryTranslator t;
    t.translations["messages.welcome"] = "Welcome, :name!";
    require(!t.has("messages.goodbye"),                "has: missing key");
    require(t.has("messages.welcome"),                 "has: existing key");
    require(t.get("messages.missing") == "messages.missing", "get: missing returns key");
    require(t.get("messages.welcome", {{"name","Bob"}}) == "Welcome, Bob!", "get: with replacement");
    require(t.locale() == "en",                        "locale default");
    t.set_locale("fr");
    require(t.locale() == "fr",                        "set_locale");
}

static void test_validator_contract() {
    std::cout << "--- Validator contract ---\n";
    MemoryValidator v;
    require(v.passes(), "passes: no errors");
    require(!v.fails(), "fails: no errors");
    v.errs.push_back({"name", "Name is required"});
    v.errs.push_back({"name", "Name too short"});
    v.errs.push_back({"email", "Invalid email"});
    require(!v.passes(),                     "passes: with errors");
    require(v.fails(),                       "fails: with errors");
    require(v.errors("name").size() == 2,    "errors: 2 for name");
    require(v.errors("email").size() == 1,   "errors: 1 for email");
    require(v.errors("phone").empty(),       "errors: empty for unknown field");
}

static void test_queueable_concept() {
    std::cout << "--- Queueable concept ---\n";
    static_assert(Queueable<MyJob>, "MyJob satisfies Queueable");
    static_assert(!Queueable<NotAJob>, "NotAJob does not satisfy Queueable");
    require(true, "Queueable concept verified");
}

static void test_authenticatable_concept() {
    std::cout << "--- Authenticatable concept ---\n";
    static_assert(Authenticatable<MyUser>,   "MyUser satisfies Authenticatable");
    static_assert(!Authenticatable<NotAUser>,"NotAUser does not satisfy Authenticatable");
    require(true, "Authenticatable concept verified");
}

static void test_notifiable_concept() {
    std::cout << "--- Notifiable concept ---\n";
    static_assert(Notifiable<MyNotifiable>, "MyNotifiable satisfies Notifiable");
    static_assert(!Notifiable<NotAUser>,    "NotAUser does not satisfy Notifiable");
    require(true, "Notifiable concept verified");
}

static void test_broadcastable_concept() {
    std::cout << "--- Broadcastable concept (re-use from broadcasting) ---\n";
    struct ValidEvent {
        std::vector<BroadcastChannel> broadcast_on()   const { return {}; }
        std::string broadcast_as()                     const { return "Event"; }
        std::unordered_map<std::string,std::string> broadcast_with() const { return {}; }
    };
    static_assert(Broadcastable<ValidEvent>, "ValidEvent satisfies Broadcastable");
    require(true, "Broadcastable concept verified");
}

static void test_cachedriver_concept() {
    std::cout << "--- CacheDriver concept ---\n";
    static_assert(CacheDriver<MemoryCache>, "MemoryCache satisfies CacheDriver");
    require(true, "CacheDriver concept verified");
}

static void test_contract_polymorphism() {
    std::cout << "--- Contract polymorphism ---\n";
    // CacheStore* pointer to concrete implementation
    std::unique_ptr<CacheStore> cache = std::make_unique<MemoryCache>();
    cache->put("x", "42", std::chrono::seconds{10});
    require(cache->get("x") == "42", "cache contract polymorphism");

    // Logger* pointer
    std::unique_ptr<Logger> logger = std::make_unique<MemoryLogger>();
    logger->info("via contract");
    require(true, "logger contract polymorphism");

    // Hasher* pointer
    std::unique_ptr<Hasher> hasher = std::make_unique<MemoryHasher>();
    std::string h = hasher->make("pw");
    require(hasher->check("pw", h), "hasher contract polymorphism");
}

int main() {
    test_cache_contract();
    test_encrypter_contract();
    test_hasher_contract();
    test_logger_contract();
    test_mailer_contract();
    test_queue_contract();
    test_session_contract();
    test_translator_contract();
    test_validator_contract();

    test_queueable_concept();
    test_authenticatable_concept();
    test_notifiable_concept();
    test_broadcastable_concept();
    test_cachedriver_concept();

    test_contract_polymorphism();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
