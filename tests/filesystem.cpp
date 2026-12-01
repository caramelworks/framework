// tests/filesystem.cpp — unit tests for caramel Storage / local disk
#include <caramel/filesystem/storage.hpp>
#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// RAII temp directory
struct TempDir {
    fs::path path;
    explicit TempDir(const std::string &prefix = "caramel_fs_test_") {
        path = fs::temp_directory_path() / (prefix + std::to_string(
            std::chrono::system_clock::now().time_since_epoch().count()));
        fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

// ---------------------------------------------------------------------------

static void test_put_get_exists() {
    std::cout << "--- put / get / exists ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);

    require(!disk.exists("hello.txt"),           "file absent before put");
    require(disk.put("hello.txt", "world"),      "put returns true");
    require(disk.exists("hello.txt"),            "file exists after put");
    require(disk.get("hello.txt") == "world",    "get returns content");
}

static void test_nested_put() {
    std::cout << "--- nested directory put ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    require(disk.put("a/b/c.txt", "deep"), "nested put succeeds");
    require(disk.get("a/b/c.txt") == "deep", "nested get correct");
}

static void test_try_get() {
    std::cout << "--- try_get ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    require(!disk.try_get("missing").has_value(), "try_get nullopt for missing");
    disk.put("x.txt", "hi");
    auto v = disk.try_get("x.txt");
    require(v.has_value() && *v == "hi", "try_get returns content");
}

static void test_delete() {
    std::cout << "--- delete ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    disk.put("del.txt", "data");
    require(disk.delete_("del.txt"),    "delete returns true");
    require(!disk.exists("del.txt"),    "file absent after delete");
    require(!disk.delete_("del.txt"),   "delete of missing returns false");
}

static void test_copy_move() {
    std::cout << "--- copy / move ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    disk.put("src.txt", "content");

    require(disk.copy("src.txt", "dst.txt"), "copy succeeds");
    require(disk.exists("src.txt"),          "source still present");
    require(disk.get("dst.txt") == "content", "destination has content");

    require(disk.move("src.txt", "moved.txt"), "move succeeds");
    require(!disk.exists("src.txt"),           "source gone after move");
    require(disk.get("moved.txt") == "content", "moved file has content");
}

static void test_append_prepend() {
    std::cout << "--- append / prepend ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    disk.put("log.txt", "line1\n");
    disk.append("log.txt", "line2\n");
    require(disk.get("log.txt") == "line1\nline2\n", "append works");
    disk.prepend("log.txt", "line0\n");
    require(disk.get("log.txt") == "line0\nline1\nline2\n", "prepend works");
}

static void test_size() {
    std::cout << "--- size ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    disk.put("s.txt", "hello");
    require(disk.size("s.txt") == 5, "size is 5");
}

static void test_files_directories() {
    std::cout << "--- files / directories ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    disk.put("root.txt", "r");
    disk.put("sub/a.txt", "a");
    disk.put("sub/b.txt", "b");

    auto f = disk.files("");
    require(f.size() == 1, "files() returns 1 file in root");
    // Check it's root.txt
    require(f[0].find("root.txt") != std::string::npos, "root.txt found");

    auto dirs = disk.directories("");
    require(dirs.size() == 1, "directories() returns 1 subdir");

    auto af = disk.all_files("");
    require(af.size() == 3, "all_files() returns 3 files recursively");
}

static void test_make_delete_directory() {
    std::cout << "--- make/delete directory ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    require(disk.make_directory("newdir/sub"), "make_directory succeeds");
    disk.put("newdir/sub/f.txt", "x");
    require(disk.exists("newdir/sub/f.txt"), "file in created dir exists");
    require(disk.delete_directory("newdir"), "delete_directory succeeds");
    require(!disk.exists("newdir/sub/f.txt"), "file gone after directory delete");
}

static void test_url() {
    std::cout << "--- url ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path, "/files");
    require(disk.url("images/cat.png") == "/files/images/cat.png", "url built correctly");
}

static void test_mime_type() {
    std::cout << "--- mime_type ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    require(disk.mime_type("img.png")   == "image/png",          "png mime");
    require(disk.mime_type("doc.pdf")   == "application/pdf",    "pdf mime");
    require(disk.mime_type("data.json") == "application/json",   "json mime");
    require(disk.mime_type("unknown.xyz")=="application/octet-stream", "fallback mime");
}

static void test_path_traversal() {
    std::cout << "--- path traversal guard ---\n";
    TempDir tmp;
    LocalDisk disk(tmp.path);
    bool threw = false;
    try { disk.resolve("../../etc/passwd"); }
    catch (const StorageException &) { threw = true; }
    require(threw, "path traversal throws StorageException");
}

static void test_storage_manager() {
    std::cout << "--- StorageManager ---\n";
    TempDir tmp;
    StorageManager mgr;
    mgr.add_disk("local", tmp.path);
    mgr.disk("local").put("f.txt", "hi");
    require(mgr.disk("local").get("f.txt") == "hi", "manager disk works");
    require(mgr.has_disk("local"),  "has_disk true");
    require(!mgr.has_disk("s3"),    "has_disk false for unknown");
    bool threw = false;
    try { mgr.disk("s3"); } catch (const StorageException &) { threw = true; }
    require(threw, "unknown disk throws");
}

int main() {
    test_put_get_exists();
    test_nested_put();
    test_try_get();
    test_delete();
    test_copy_move();
    test_append_prepend();
    test_size();
    test_files_directories();
    test_make_delete_directory();
    test_url();
    test_mime_type();
    test_path_traversal();
    test_storage_manager();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
