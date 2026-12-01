// tests/redis.cpp — unit tests for caramel::redis (RESP protocol + live integration)
//
// RESP encoder/decoder tests run always.
// Live Redis tests run only if a Redis server is available on 127.0.0.1:6379.
#include <caramel/redis/redis.hpp>
#include <iostream>
#include <string>
#include <vector>

static int passed = 0;
static int failed = 0;
static int skipped = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

static void skip(const char *msg) {
    ++skipped;
    std::cout << "  SKIP: " << msg << "\n";
}

using namespace caramel::redis;

// ---------------------------------------------------------------------------
// RESP Encoder tests
// ---------------------------------------------------------------------------
static void test_encoder() {
    std::cout << "--- RespEncoder ---\n";

    // Single arg
    auto ping = RespEncoder::encode({"PING"});
    require(ping == "*1\r\n$4\r\nPING\r\n", "PING encodes correctly");

    // Two args
    auto get = RespEncoder::encode({"GET", "mykey"});
    require(get == "*2\r\n$3\r\nGET\r\n$5\r\nmykey\r\n", "GET encodes correctly");

    // Three args
    auto set = RespEncoder::encode({"SET", "k", "v"});
    require(set == "*3\r\n$3\r\nSET\r\n$1\r\nk\r\n$1\r\nv\r\n", "SET encodes correctly");

    // Empty value arg
    auto set_empty = RespEncoder::encode({"SET", "k", ""});
    require(set_empty == "*3\r\n$3\r\nSET\r\n$1\r\nk\r\n$0\r\n\r\n", "SET with empty value");

    // Binary-safe (spaces in key)
    auto set_space = RespEncoder::encode({"SET", "my key", "hello world"});
    require(set_space == "*3\r\n$3\r\nSET\r\n$6\r\nmy key\r\n$11\r\nhello world\r\n",
            "binary-safe key with spaces");
}

// ---------------------------------------------------------------------------
// RESP Decoder tests
// ---------------------------------------------------------------------------
static void test_decoder() {
    std::cout << "--- RespDecoder ---\n";

    // Simple string
    {
        RespDecoder dec("+OK\r\n");
        auto v = dec.decode();
        require(v.is_string() && v.as_string() == "OK", "simple string +OK");
    }

    // Error
    {
        RespDecoder dec("-ERR unknown command\r\n");
        auto v = dec.decode();
        require(v.is_error() && v.as_error().message == "ERR unknown command", "error message");
    }

    // Integer
    {
        RespDecoder dec(":42\r\n");
        auto v = dec.decode();
        require(v.is_integer() && v.as_integer() == 42, "positive integer");
    }
    {
        RespDecoder dec(":-7\r\n");
        auto v = dec.decode();
        require(v.is_integer() && v.as_integer() == -7, "negative integer");
    }
    {
        RespDecoder dec(":0\r\n");
        auto v = dec.decode();
        require(v.is_integer() && v.as_integer() == 0, "zero integer");
    }

    // Bulk string
    {
        RespDecoder dec("$5\r\nhello\r\n");
        auto v = dec.decode();
        require(v.is_string() && v.as_string() == "hello", "bulk string");
    }
    {
        RespDecoder dec("$0\r\n\r\n");
        auto v = dec.decode();
        require(v.is_string() && v.as_string() == "", "empty bulk string");
    }
    {
        RespDecoder dec("$-1\r\n");
        auto v = dec.decode();
        require(v.is_null(), "null bulk string ($-1)");
    }

    // Array
    {
        RespDecoder dec("*3\r\n$3\r\nfoo\r\n$3\r\nbar\r\n:42\r\n");
        auto v = dec.decode();
        require(v.is_array() && v.size() == 3, "array with 3 elements");
        require(v[0].is_string() && v[0].as_string() == "foo", "array[0] == foo");
        require(v[1].is_string() && v[1].as_string() == "bar", "array[1] == bar");
        require(v[2].is_integer() && v[2].as_integer() == 42, "array[2] == 42");
    }
    {
        RespDecoder dec("*0\r\n");
        auto v = dec.decode();
        require(v.is_array() && v.size() == 0, "empty array");
    }
    {
        RespDecoder dec("*-1\r\n");
        auto v = dec.decode();
        require(v.is_null(), "null array (*-1)");
    }

    // Nested array
    {
        RespDecoder dec("*2\r\n*2\r\n:1\r\n:2\r\n+nested\r\n");
        auto v = dec.decode();
        require(v.is_array() && v.size() == 2, "nested array size");
        require(v[0].is_array() && v[0].size() == 2, "inner array");
        require(v[0][0].as_integer() == 1, "nested[0][0] == 1");
        require(v[1].as_string() == "nested", "nested[1] == 'nested'");
    }

    // Consumed bytes
    {
        std::string buf = "+OK\r\n+PONG\r\n";
        RespDecoder dec(buf);
        auto v1 = dec.decode();
        require(v1.as_string() == "OK", "first value from multi");
        require(dec.consumed() == 5, "consumed 5 bytes for +OK\\r\\n");
        RespDecoder dec2(std::string_view(buf).substr(dec.consumed()));
        auto v2 = dec2.decode();
        require(v2.as_string() == "PONG", "second value from multi");
    }

    // Error cases
    bool threw = false;
    try { RespDecoder("").decode(); } catch (const std::runtime_error &) { threw = true; }
    require(threw, "empty buffer throws");

    threw = false;
    try { RespDecoder("$5\r\nhell").decode(); } catch (const std::runtime_error &) { threw = true; }
    require(threw, "incomplete bulk throws");
}

// ---------------------------------------------------------------------------
// RespValue helpers
// ---------------------------------------------------------------------------
static void test_resp_value() {
    std::cout << "--- RespValue ---\n";

    RespValue null_val;
    require(null_val.is_null(), "default is null");

    RespValue ok_val(std::string("OK"));
    require(ok_val.ok(), "\"OK\" string is truthy");

    RespValue one(int64_t(1));
    require(one.ok(), "integer 1 is truthy");

    RespValue zero(int64_t(0));
    require(!zero.ok(), "integer 0 is not truthy");

    RespValue err(RespError{"ERR something"});
    require(err.is_error(), "error value detected");
    require(!err.ok(), "error is not ok");
}

// ---------------------------------------------------------------------------
// Live Redis integration tests (skipped if Redis unavailable)
// ---------------------------------------------------------------------------
static void test_live_redis() {
    std::cout << "--- Live Redis (127.0.0.1:6379) ---\n";

    auto opt = try_connect();
    if (!opt) {
        skip("Redis not available — skipping live tests");
        return;
    }
    auto &r = *opt;

    // Clean slate
    r.flush_db();

    // PING
    require(r.ping(), "PING returns PONG");

    // SET / GET
    require(r.set("test:str", "hello"), "SET returns OK");
    auto got = r.get("test:str");
    require(got.has_value() && *got == "hello", "GET returns stored value");

    auto miss = r.get("test:missing");
    require(!miss.has_value(), "GET missing key returns nullopt");

    // DEL / EXISTS
    require(r.exists("test:str"), "EXISTS after SET");
    require(r.del("test:str") == 1, "DEL returns count");
    require(!r.exists("test:str"), "!EXISTS after DEL");

    // INCR / INCRBY / DECR
    r.set("test:counter", "10");
    require(r.incr("test:counter") == 11, "INCR");
    require(r.incrby("test:counter", 5) == 16, "INCRBY 5");
    require(r.decr("test:counter") == 15, "DECR");

    // EXPIRE / TTL
    r.set("test:expiring", "value");
    require(r.expire("test:expiring", std::chrono::seconds(60)), "EXPIRE returns true");
    auto ttl_val = r.ttl("test:expiring");
    require(ttl_val > 0 && ttl_val <= 60, "TTL within range");

    // MSET / MGET
    r.mset({{"test:a", "aaa"}, {"test:b", "bbb"}});
    auto multi = r.mget({"test:a", "test:b", "test:c"});
    require(multi.size() == 3, "MGET returns 3 elements");
    require(multi[2] == std::nullopt, "MGET missing returns nullopt");

    // LIST commands
    r.del("test:list");
    require(r.rpush("test:list", "one") == 1, "RPUSH first element");
    require(r.rpush("test:list", "two") == 2, "RPUSH second element");
    require(r.lpush("test:list", "zero") == 3, "LPUSH third element");
    require(r.llen("test:list") == 3, "LLEN == 3");
    auto range = r.lrange("test:list", 0, -1);
    require(range.size() == 3, "LRANGE 0 -1 returns 3 elements");
    require(range[0] == "zero", "LRANGE[0] == zero");
    require(r.lpop("test:list").value_or("") == "zero", "LPOP returns first");
    require(r.rpop("test:list").value_or("") == "two",  "RPOP returns last");

    // HASH commands
    r.del("test:hash");
    require(r.hset("test:hash", "name", "Alice"), "HSET name");
    require(r.hset("test:hash", "age", "30"), "HSET age");
    require(r.hget("test:hash", "name").value_or("") == "Alice", "HGET name");
    require(!r.hget("test:hash", "missing").has_value(), "HGET missing returns nullopt");
    auto hmap = r.hgetall("test:hash");
    require(hmap.size() == 2, "HGETALL returns 2 fields");
    require(hmap.at("name") == "Alice", "HGETALL[name] == Alice");
    require(r.hdel("test:hash", "age"), "HDEL age");
    require(r.hgetall("test:hash").size() == 1, "HGETALL after HDEL has 1 field");

    // SET with TTL
    require(r.set("test:ttlkey", "val", std::chrono::seconds(10)), "SET with TTL");
    require(r.ttl("test:ttlkey") > 0, "TTL > 0 for key with EX");

    // Cleanup
    r.flush_db();
}

int main() {
    test_encoder();
    test_decoder();
    test_resp_value();
    test_live_redis();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed";
    if (skipped) std::cout << ", " << skipped << " skipped";
    std::cout << "\n";
    return failed == 0 ? 0 : 1;
}
