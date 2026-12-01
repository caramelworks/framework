#include <caramel/session/session_manager.hpp>
#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>
#include <unistd.h>

using namespace caramel;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Helpers shared by both driver tests
// ---------------------------------------------------------------------------
static void run_basic_tests(SessionManager &sm, const char *driver) {
    std::cout << "--- basic ops [" << driver << "] ---\n";
    auto s = sm.create();
    std::string id = s.id();
    require(id.size() == 40, "id is 40 hex chars");

    s.put("user", "alice");
    s.put("count", int64_t(7));
    s.save();

    // Resume from same ID
    auto s2 = sm.start(id);
    require(s2.get("user").value_or("") == "alice", "persisted string key");
    require(s2.get("count").value_or("") == "7", "persisted int key");
    require(!s2.has("missing"), "missing key returns false");
    require(s2.get("missing", "default") == "default", "default value returned");
}

static void run_forget_flush_tests(SessionManager &sm, const char *driver) {
    std::cout << "--- forget/flush [" << driver << "] ---\n";
    auto s = sm.create();
    s.put("a", "1"); s.put("b", "2"); s.save();

    auto s2 = sm.start(s.id());
    s2.forget("a"); s2.save();

    auto s3 = sm.start(s.id());
    require(!s3.has("a"), "forgotten key absent");
    require(s3.has("b"), "other key survives forget");

    s3.flush(); s3.save();
    auto s4 = sm.start(s.id());
    require(!s4.has("b"), "flush clears all keys");
}

static void run_regenerate_tests(SessionManager &sm, const char *driver) {
    std::cout << "--- regenerate [" << driver << "] ---\n";
    auto s = sm.create();
    s.put("x", "y"); s.save();
    std::string old_id = s.id();

    std::string new_id = s.regenerate(/*destroy_old=*/true);
    s.save();
    require(new_id != old_id, "new id differs");
    require(new_id.size() == 40, "new id is 40 chars");

    // Data survives regeneration
    auto s2 = sm.start(new_id);
    require(s2.get("x").value_or("") == "y", "data survives regenerate");

    // Old id should produce empty session
    auto old_s = sm.start(old_id);
    require(!old_s.has("x"), "old id destroyed");
}

static void run_flash_tests(SessionManager &sm, const char *driver) {
    std::cout << "--- flash [" << driver << "] ---\n";
    auto s = sm.create();
    s.flash("msg", "Welcome!");
    s.save();

    // First request: flash key visible
    auto s2 = sm.start(s.id());
    require(s2.get("msg").value_or("") == "Welcome!", "flash key visible first time");
    // Age the flash (don't re-flash)
    s2.save();

    // Second request: flash key aged out
    auto s3 = sm.start(s.id());
    require(!s3.has("msg"), "flash key aged out after save");
}

static void run_special_chars_test(SessionManager &sm, const char *driver) {
    std::cout << "--- special chars in values [" << driver << "] ---\n";
    auto s = sm.create();
    s.put("key=eq", "val\nwith=eq&newline");
    s.save();

    auto s2 = sm.start(s.id());
    require(s2.get("key=eq").value_or("") == "val\nwith=eq&newline",
            "special chars round-trip");
}

static void run_destroy_test(SessionManager &sm, const char *driver) {
    std::cout << "--- destroy [" << driver << "] ---\n";
    auto s = sm.create();
    s.put("k", "v"); s.save();
    std::string id = s.id();

    sm.destroy(id);
    auto s2 = sm.start(id);
    require(!s2.has("k"), "data gone after destroy");
}

static void run_id_uniqueness_test(SessionManager &sm, const char *driver) {
    std::cout << "--- id uniqueness [" << driver << "] ---\n";
    std::string id1 = sm.create().id();
    std::string id2 = sm.create().id();
    require(id1 != id2, "consecutive sessions have different IDs");
}

// ---------------------------------------------------------------------------
// Run all tests for a driver
// ---------------------------------------------------------------------------
static void test_driver(SessionManager sm, const char *driver) {
    run_basic_tests(sm, driver);
    run_forget_flush_tests(sm, driver);
    run_regenerate_tests(sm, driver);
    run_flash_tests(sm, driver);
    run_special_chars_test(sm, driver);
    run_destroy_test(sm, driver);
    run_id_uniqueness_test(sm, driver);
}

int main() {
    // --- Array driver ---
    test_driver(SessionManager::with_array(), "array");

    // --- File driver ---
    auto tmp_dir = std::filesystem::temp_directory_path()
                   / ("caramel_session_test_" + std::to_string(getpid()));
    std::filesystem::create_directories(tmp_dir);

    test_driver(SessionManager::with_files(tmp_dir), "file");

    // Cleanup
    std::filesystem::remove_all(tmp_dir);

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
