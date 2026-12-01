// tests/translation.cpp — unit tests for Translator / Lang
#include <caramel/translation/translator.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------

static void test_basic_get() {
    std::cout << "--- Translator::get ---\n";
    Translator t("en");
    t.add_translations("en", "messages", {
        {"welcome", "Welcome!"},
        {"goodbye", "Goodbye!"},
    });
    require(t.get("messages.welcome") == "Welcome!", "get welcome");
    require(t.get("messages.goodbye") == "Goodbye!", "get goodbye");
    require(t.get("messages.missing") == "messages.missing", "missing returns key");
}

static void test_replacement() {
    std::cout << "--- Translator replacement ---\n";
    Translator t("en");
    t.add_translations("en", "messages", {
        {"hello", "Hello, :name!"},
        {"greet", "Dear :Name,"},  // :Name → capitalised
    });
    require(t.get("messages.hello", {{"name","Alice"}}) == "Hello, Alice!", ":name replaced");
    require(t.get("messages.greet", {{"name","bob"}}) == "Dear Bob,", ":Name capitalised");
}

static void test_fallback_locale() {
    std::cout << "--- Translator fallback locale ---\n";
    Translator t("fr", "en");
    t.add_translations("en", "messages", {{"welcome", "Welcome!"}});
    // "fr" has no "welcome", should fall back to "en"
    require(t.get("messages.welcome") == "Welcome!", "fallback to en");

    // If fr has its own translation, use it
    t.add_translations("fr", "messages", {{"welcome", "Bienvenue!"}});
    require(t.get("messages.welcome") == "Bienvenue!", "fr locale wins");
}

static void test_set_locale() {
    std::cout << "--- Translator::set_locale ---\n";
    Translator t("en");
    t.add_translations("en", "app", {{"name", "My App"}});
    t.add_translations("de", "app", {{"name", "Meine App"}});
    require(t.get("app.name") == "My App", "en default");
    t.set_locale("de");
    require(t.get("app.name") == "Meine App", "de after set_locale");
}

static void test_has() {
    std::cout << "--- Translator::has ---\n";
    Translator t("en");
    t.add_translations("en", "auth", {{"failed", "Invalid credentials"}});
    require(t.has("auth.failed"), "has existing key");
    require(!t.has("auth.missing"), "not has missing key");
}

static void test_plural_simple() {
    std::cout << "--- Translator plural simple (singular|plural) ---\n";
    Translator t("en");
    t.add_translations("en", "app", {
        {"apples", "one apple|many apples"},
    });
    require(t.choice("app.apples", 1) == "one apple",   "singular (1)");
    require(t.choice("app.apples", 0) == "many apples", "plural (0)");
    require(t.choice("app.apples", 5) == "many apples", "plural (5)");
}

static void test_plural_range() {
    std::cout << "--- Translator plural range syntax ---\n";
    Translator t("en");
    t.add_translations("en", "app", {
        {"items", "{0}no items|{1}one item|{2,*}:count items"},
    });
    require(t.choice("app.items", 0) == "no items",    "range 0");
    require(t.choice("app.items", 1) == "one item",    "range 1");
    require(t.choice("app.items", 5) == "5 items",     "range 2,* with :count");
    require(t.choice("app.items", 100) == "100 items", "range 2,* large count");
}

static void test_plural_count_replacement() {
    std::cout << "--- Translator :count auto-replaced ---\n";
    Translator t("en");
    t.add_translations("en", "app", {
        {"dogs", ":count dog|:count dogs"},
    });
    require(t.choice("app.dogs", 1) == "1 dog",   ":count in singular");
    require(t.choice("app.dogs", 3) == "3 dogs",  ":count in plural");
}

static void test_free_function() {
    std::cout << "--- __() free function ---\n";
    Lang::set_locale("en");
    Lang::add("en", "ui", {{"save", "Save"}});
    require(__("ui.save") == "Save", "__() returns translation");
    require(__("ui.missing") == "ui.missing", "__() returns key on miss");
}

static void test_all() {
    std::cout << "--- Translator::all ---\n";
    Translator t("en");
    t.add_translations("en", "auth", {
        {"login",  "Login"},
        {"logout", "Logout"},
    });
    auto all = t.all("en", "auth");
    require(all.size() == 2,            "all returns 2 entries");
    require(all.at("login") == "Login", "login entry");
    require(t.all("fr", "auth").empty(), "empty for missing locale");
}

static void test_set_single() {
    std::cout << "--- Translator::set single key ---\n";
    Translator t("en");
    t.set("en", "flash.success", "Success!");
    require(t.get("flash.success") == "Success!", "set single key");
}

static void test_no_fallback_same_locale() {
    std::cout << "--- Translator no double-lookup when locale==fallback ---\n";
    Translator t("en", "en");
    t.add_translations("en", "g", {{"k", "v"}});
    require(t.get("g.k") == "v", "locale==fallback works");
    require(t.get("g.missing") == "g.missing", "missing returns key");
}

int main() {
    test_basic_get();
    test_replacement();
    test_fallback_locale();
    test_set_locale();
    test_has();
    test_plural_simple();
    test_plural_range();
    test_plural_count_replacement();
    test_free_function();
    test_all();
    test_set_single();
    test_no_fallback_same_locale();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
