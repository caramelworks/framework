// tests/remote_storage.cpp — unit tests for caramel::HttpRemoteDisk and caramel::S3Disk
//
// All network calls are intercepted via Http::fake() — no real server required.
#include <caramel/filesystem/remote.hpp>
#include <iostream>
#include <string>

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

using namespace caramel;

// ---------------------------------------------------------------------------
// HttpRemoteDisk tests (using Http::fake)
// ---------------------------------------------------------------------------
static void test_http_remote_put_get() {
    std::cout << "--- HttpRemoteDisk: put / get ---\n";

    HttpRemoteConfig cfg{"http://storage.example.com/mybucket", "/files"};
    HttpRemoteDisk disk(cfg);

    // PUT should send PUT to base_url/path, return true on 200
    Http::fake([](const HttpRequestRecord &rec) -> HttpResponse {
        if (rec.method == "PUT" && rec.url.find("/hello.txt") != std::string::npos)
            return {200, ""}; // PUT accepted
        if (rec.method == "GET" && rec.url.find("/hello.txt") != std::string::npos)
            return {200, "Hello, world!"};
        return {404, ""};
    });

    require(disk.put("hello.txt", "Hello, world!"), "put() returns true on 200");
    auto content = disk.get("hello.txt");
    require(content.has_value(), "get() returns value on 200");
    require(*content == "Hello, world!", "get() returns correct body");

    Http::reset_fake();
}

static void test_http_remote_exists_delete() {
    std::cout << "--- HttpRemoteDisk: exists / delete ---\n";

    HttpRemoteConfig cfg{"http://storage.example.com/mybucket"};
    HttpRemoteDisk disk(cfg);

    Http::fake([](const HttpRequestRecord &rec) -> HttpResponse {
        if (rec.url.find("/file.bin") != std::string::npos)
            return {200, "data"};
        return {404, ""};
    });

    require(disk.exists("file.bin"), "exists() true on 200");
    require(!disk.exists("missing.txt"), "exists() false on 404");

    Http::reset_fake();

    Http::fake([](const HttpRequestRecord &rec) -> HttpResponse {
        if (rec.method == "DELETE") return {204, ""};
        return {404, ""};
    });

    require(disk.delete_("file.bin"), "delete_() returns true on 204");
    Http::reset_fake();
}

static void test_http_remote_files() {
    std::cout << "--- HttpRemoteDisk: files() ---\n";

    HttpRemoteConfig cfg{"http://storage.example.com/mybucket"};
    HttpRemoteDisk disk(cfg);

    Http::fake([](const HttpRequestRecord &) -> HttpResponse {
        return {200, R"(["docs/readme.txt","docs/guide.txt","root.txt"])"};
    });

    auto list = disk.files("docs");
    require(list.size() == 3, "files() returns 3 entries");
    require(list[0] == "docs/readme.txt", "files()[0]");
    Http::reset_fake();
}

static void test_http_remote_url() {
    std::cout << "--- HttpRemoteDisk: url() ---\n";

    HttpRemoteConfig cfg{"http://storage.example.com/mybucket", "https://cdn.example.com"};
    HttpRemoteDisk disk(cfg);

    auto u = disk.url("images/photo.jpg");
    require(u == "https://cdn.example.com/images/photo.jpg", "url() with prefix");

    HttpRemoteConfig cfg2{"http://storage.example.com/mybucket"};
    HttpRemoteDisk disk2(cfg2);
    auto u2 = disk2.url("file.txt");
    require(u2.find("file.txt") != std::string::npos, "url() without prefix");
}

static void test_http_remote_get_missing() {
    std::cout << "--- HttpRemoteDisk: get missing ---\n";

    HttpRemoteConfig cfg{"http://storage.example.com/mybucket"};
    HttpRemoteDisk disk(cfg);

    Http::fake([](const HttpRequestRecord &) -> HttpResponse {
        return {404, "Not Found"};
    });

    auto result = disk.get("nonexistent.txt");
    require(!result.has_value(), "get() returns nullopt on 404");
    Http::reset_fake();
}

// ---------------------------------------------------------------------------
// S3Disk: Signature V4 construction tests
// ---------------------------------------------------------------------------
static void test_s3_signature_components() {
    std::cout << "--- S3Disk: signature V4 components ---\n";

    // Test HMAC-SHA256 and SHA-256 helpers
    // Known test vector: HMAC-SHA256("key", "The quick brown fox...")
    auto hash = detail::sha256("hello");
    require(hash.size() == 64, "sha256 produces 64 hex chars");
    require(hash == "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824",
            "sha256 of 'hello' correct");

    auto hmac = detail::hmac_sha256_hex("key", "The quick brown fox jumps over the lazy dog");
    require(hmac.size() == 64, "hmac_sha256 produces 64 hex chars");
    // Known value
    require(hmac == "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8",
            "hmac_sha256 known test vector");
}

static void test_s3_put_get() {
    std::cout << "--- S3Disk: put / get with fake ---\n";

    S3Config cfg;
    cfg.endpoint   = "s3.amazonaws.com";
    cfg.bucket     = "my-bucket";
    cfg.region     = "us-east-1";
    cfg.access_key = "AKIAIOSFODNN7EXAMPLE";
    cfg.secret_key = "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY";
    cfg.https      = false; // HTTP for test

    S3Disk disk(cfg);

    // Fake: capture requests to verify Authorization header is set
    bool auth_present = false;
    Http::fake([&auth_present](const HttpRequestRecord &rec) -> HttpResponse {
        // Check that Authorization header is in headers
        for (const auto &[k, v] : rec.headers) {
            if (k == "Authorization" && v.find("AWS4-HMAC-SHA256") != std::string::npos) {
                auth_present = true;
                break;
            }
        }
        if (rec.method == "PUT") return {200, ""};
        if (rec.method == "GET") return {200, "file content"};
        return {404, ""};
    });

    require(disk.put("test/file.txt", "file content"), "S3 put() returns true on 200");
    require(auth_present, "S3 request has Authorization header");
    Http::reset_fake();

    Http::fake([](const HttpRequestRecord &rec) -> HttpResponse {
        if (rec.method == "GET") return {200, "file content"};
        return {404, ""};
    });

    auto got = disk.get("test/file.txt");
    require(got.has_value() && *got == "file content", "S3 get() returns content");
    Http::reset_fake();
}

static void test_s3_url() {
    std::cout << "--- S3Disk: url() ---\n";

    S3Config cfg;
    cfg.endpoint = "s3.amazonaws.com";
    cfg.bucket   = "my-bucket";
    cfg.https    = true;

    S3Disk disk(cfg);
    auto u = disk.url("images/cat.png");
    require(u == "https://s3.amazonaws.com/my-bucket/images/cat.png", "S3 url()");
}

static void test_s3_delete_exists() {
    std::cout << "--- S3Disk: delete_ / exists ---\n";

    S3Config cfg;
    cfg.endpoint   = "localhost:9000";
    cfg.bucket     = "test";
    cfg.region     = "us-east-1";
    cfg.access_key = "user";
    cfg.secret_key = "password";
    cfg.https      = false;

    S3Disk disk(cfg);

    Http::fake([](const HttpRequestRecord &rec) -> HttpResponse {
        if (rec.method == "DELETE") return {204, ""};
        if (rec.method == "GET")    return {200, ""};
        return {404, ""};
    });

    require(disk.delete_("old/file.txt"), "S3 delete_() on 204");
    require(disk.exists("existing.txt"), "S3 exists() on 200");
    Http::reset_fake();
}

// ---------------------------------------------------------------------------
// RemoteStorageManager tests
// ---------------------------------------------------------------------------
static void test_remote_storage_manager() {
    std::cout << "--- RemoteStorageManager ---\n";

    RemoteStorageManager mgr;

    HttpRemoteConfig http_cfg{"http://files.example.com"};
    mgr.add_remote_disk("http", std::move(http_cfg));

    S3Config s3_cfg;
    s3_cfg.endpoint   = "s3.amazonaws.com";
    s3_cfg.bucket     = "my-bucket";
    s3_cfg.region     = "us-east-1";
    s3_cfg.access_key = "key";
    s3_cfg.secret_key = "secret";
    mgr.add_remote_disk("s3", std::move(s3_cfg));

    Http::fake([](const HttpRequestRecord &) { return HttpResponse{200, "data"}; });
    auto got = mgr.http_disk("http").get("test.txt");
    require(got.has_value(), "RemoteStorageManager: http_disk get()");
    Http::reset_fake();

    bool threw = false;
    try { mgr.http_disk("nonexistent"); } catch (const StorageException &) { threw = true; }
    require(threw, "unknown disk throws StorageException");

    // Verify S3 disk is accessible
    require(mgr.s3_disk("s3").url("x.txt").find("s3.amazonaws.com") != std::string::npos,
            "s3_disk accessible from manager");
}

int main() {
    test_http_remote_put_get();
    test_http_remote_exists_delete();
    test_http_remote_files();
    test_http_remote_url();
    test_http_remote_get_missing();
    test_s3_signature_components();
    test_s3_put_get();
    test_s3_url();
    test_s3_delete_exists();
    test_remote_storage_manager();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
