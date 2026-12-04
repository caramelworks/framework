#include <caramel/auth/gate.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <algorithm>

namespace {

struct User {
    int64_t id;
    bool is_admin = false;
};

struct Post {
    int64_t user_id;
    std::string title;
};

struct Article {
    int64_t author_id;
    bool published = false;
};

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

// ---- Basic allows/denies ---------------------------------------------------
void test_basic() {
    caramel::auth::Gate<User> gate;

    gate.define<Post>("view",   [](const User &, const Post &) { return true; });
    gate.define<Post>("update", [](const User &u, const Post &p) { return u.id == p.user_id; });
    gate.define("admin-only",  [](const User &u) { return u.is_admin; });

    User user1{1};
    User user2{2};
    User admin{3, true};
    Post post{1, "Hello"};

    require(gate.allows("view", user1, post), "anyone can view");
    require(gate.allows("view", user2, post), "anyone can view (user2)");
    require(gate.allows("update", user1, post), "owner can update");
    require(!gate.allows("update", user2, post), "non-owner cannot update");
    require(gate.denies("update", user2, post), "denies() is inverse of allows()");
    require(!gate.denies("update", user1, post), "denies() false for owner");
    require(gate.allows("admin-only", admin), "admin passes admin-only");
    require(!gate.allows("admin-only", user1), "non-admin fails admin-only");
    require(!gate.allows("admin-only", user2), "non-admin fails admin-only (user2)");

    std::cout << "  basic: 9 assertions passed\n";
}

// ---- authorize() throws on denial ------------------------------------------
void test_authorize() {
    caramel::auth::Gate<User> gate;
    gate.define<Post>("edit", [](const User &u, const Post &p) { return u.id == p.user_id; });
    gate.define("write", [](const User &u) { return !u.is_admin; });

    User user{1};
    Post post{1};
    Post other_post{2, "other"};

    // Passes silently
    gate.authorize("edit", user, post);
    gate.authorize("write", user);

    // Throws on denial (model)
    bool threw = false;
    try {
        gate.authorize("edit", user, other_post);
    } catch (const caramel::auth::AuthorizationException &e) {
        threw = true;
        require(std::string(e.what()).find("edit") != std::string::npos,
                "exception message contains ability name");
    }
    require(threw, "authorize throws AuthorizationException on denial");

    // Throws on denial (no-model)
    threw = false;
    User admin{2, true};
    try {
        gate.authorize("write", admin);
    } catch (const caramel::auth::AuthorizationException &) {
        threw = true;
    }
    require(threw, "authorize throws for no-model ability denial");

    std::cout << "  authorize: 5 assertions passed\n";
}

// ---- before hook -----------------------------------------------------------
void test_before_hook() {
    caramel::auth::Gate<User> gate;
    gate.define<Post>("update", [](const User &u, const Post &p) { return u.id == p.user_id; });
    gate.define("write", [](const User &) { return false; }); // normally forbidden

    // Super-admin bypasses all checks
    gate.before([](const User &u, std::string_view) -> std::optional<bool> {
        if (u.is_admin) return true;
        return std::nullopt;
    });

    User admin{3, true};
    User user{1};
    Post other_post{2, "other"};

    require(gate.allows("update", admin, other_post), "admin bypasses ability via before hook");
    require(!gate.allows("update", user, other_post), "non-admin still constrained by ability");
    require(gate.allows("write", admin), "admin bypasses write via before hook");
    require(!gate.allows("write", user), "non-admin fails write");

    // before hook returning false should also short-circuit
    caramel::auth::Gate<User> gate2;
    gate2.define("read", [](const User &) { return true; }); // normally allowed
    gate2.before([](const User &u, std::string_view) -> std::optional<bool> {
        if (u.id == 999) return false; // blocked user
        return std::nullopt;
    });

    User blocked{999};
    User normal{1};
    require(!gate2.allows("read", blocked), "before hook false blocks normally-allowed ability");
    require(gate2.allows("read", normal), "normal user still allowed");

    std::cout << "  before hook: 6 assertions passed\n";
}

// ---- after hook ------------------------------------------------------------
void test_after_hook() {
    caramel::auth::Gate<User> gate;
    gate.define("write", [](const User &) { return true; }); // normally allowed

    // After hook: banned users are always denied
    gate.after([](const User &u, std::string_view, bool) -> std::optional<bool> {
        if (u.id == 999) return false;
        return std::nullopt;
    });

    User regular{1};
    User banned{999};

    require(gate.allows("write", regular), "regular user allowed by write ability");
    require(!gate.allows("write", banned), "banned user denied via after hook");

    // After hook that returns true overrides false result
    caramel::auth::Gate<User> gate2;
    gate2.define("secret", [](const User &) { return false; }); // normally denied
    gate2.after([](const User &u, std::string_view, bool) -> std::optional<bool> {
        if (u.is_admin) return true; // admin override in after hook
        return std::nullopt;
    });

    User admin{3, true};
    User normal{1};
    require(gate2.allows("secret", admin), "admin override via after hook");
    require(!gate2.allows("secret", normal), "non-admin still denied");

    std::cout << "  after hook: 4 assertions passed\n";
}

// ---- multiple before/after hooks -------------------------------------------
void test_hook_ordering() {
    caramel::auth::Gate<User> gate;
    gate.define("action", [](const User &) { return false; });

    std::vector<int> call_order;

    gate.before([&](const User &, std::string_view) -> std::optional<bool> {
        call_order.push_back(1);
        return std::nullopt;
    });
    gate.before([&](const User &, std::string_view) -> std::optional<bool> {
        call_order.push_back(2);
        return std::nullopt;
    });
    gate.after([&](const User &, std::string_view, bool r) -> std::optional<bool> {
        call_order.push_back(3);
        return std::nullopt;
    });
    gate.after([&](const User &, std::string_view, bool r) -> std::optional<bool> {
        call_order.push_back(4);
        return std::nullopt;
    });

    User user{1};
    gate.allows("action", user);

    require(call_order.size() == 4, "all hooks called");
    require(call_order[0] == 1 && call_order[1] == 2, "before hooks in order");
    require(call_order[2] == 3 && call_order[3] == 4, "after hooks in order");

    // Before short-circuit stops further before hooks
    caramel::auth::Gate<User> gate2;
    gate2.define("x", [](const User &) { return false; });
    std::vector<int> order2;
    gate2.before([&](const User &, std::string_view) -> std::optional<bool> {
        order2.push_back(1);
        return true; // short-circuit
    });
    gate2.before([&](const User &, std::string_view) -> std::optional<bool> {
        order2.push_back(2); // should NOT be called
        return std::nullopt;
    });
    gate2.allows("x", user);
    require(order2.size() == 1 && order2[0] == 1, "before short-circuit skips later before hooks");

    std::cout << "  hook ordering: 5 assertions passed\n";
}

// ---- has() and abilities() -------------------------------------------------
void test_inspection() {
    caramel::auth::Gate<User> gate;
    gate.define("view",   [](const User &) { return true; });
    gate.define("create", [](const User &) { return true; });
    gate.define<Post>("update", [](const User &u, const Post &p) { return u.id == p.user_id; });

    require(gate.has("view"), "has() finds view");
    require(gate.has("create"), "has() finds create");
    require(gate.has("update"), "has() finds update");
    require(!gate.has("delete"), "has() returns false for unregistered");

    auto names = gate.abilities();
    require(names.size() == 3, "abilities() returns 3 entries");
    // All 3 names present (order not guaranteed)
    auto has_name = [&](const std::string &n) {
        return std::ranges::any_of(names, [&](const auto &s) { return s == n; });
    };
    require(has_name("view"), "abilities() contains view");
    require(has_name("create"), "abilities() contains create");
    require(has_name("update"), "abilities() contains update");

    std::cout << "  inspection: 7 assertions passed\n";
}

// ---- undefined ability returns false (no throw) ----------------------------
void test_undefined_ability() {
    caramel::auth::Gate<User> gate;
    User user{1};
    Post post{1, "title"};

    require(!gate.allows("nonexistent", user), "undefined no-model ability → false");
    require(!gate.allows("nonexistent", user, post), "undefined model ability → false");
    require(gate.denies("nonexistent", user), "denies() true for undefined");

    std::cout << "  undefined ability: 3 assertions passed\n";
}

// ---- Policy registration ---------------------------------------------------
struct PostPolicy {
    void register_abilities(caramel::auth::Gate<User> &g) {
        g.define<Post>("view",   [](const User &, const Post &) { return true; });
        g.define<Post>("create", [](const User &, const Post &) { return true; });
        g.define<Post>("update", [](const User &u, const Post &p) { return u.id == p.user_id; });
        g.define<Post>("delete", [](const User &u, const Post &p) {
            return u.is_admin || u.id == p.user_id;
        });
    }
};

struct ArticlePolicy {
    bool require_published;
    explicit ArticlePolicy(bool rp = false) : require_published(rp) {}

    void register_abilities(caramel::auth::Gate<User> &g) {
        g.define<Article>("read", [rp = require_published](const User &, const Article &a) {
            return !rp || a.published;
        });
        g.define<Article>("edit", [](const User &u, const Article &a) {
            return u.id == a.author_id;
        });
    }
};

void test_policy() {
    caramel::auth::Gate<User> gate;
    gate.policy<PostPolicy>();

    User user1{1};
    User user2{2};
    User admin{3, true};
    Post post{1, "Hello"};

    require(gate.allows("view",   user2, post), "policy: anyone can view");
    require(gate.allows("create", user1, post), "policy: anyone can create");
    require(gate.allows("update", user1, post), "policy: owner can update");
    require(!gate.allows("update", user2, post), "policy: non-owner cannot update");
    require(gate.allows("delete", user1, post), "policy: owner can delete");
    require(!gate.allows("delete", user2, post), "policy: non-owner cannot delete");
    require(gate.allows("delete", admin, post), "policy: admin can delete");

    // Policy with constructor arg
    caramel::auth::Gate<User> gate2;
    gate2.policy<ArticlePolicy>(true); // require_published = true

    Article draft{1, false};
    Article published_article{1, true};
    User author{1};
    User reader{2};

    require(!gate2.allows("read", reader, draft), "policy arg: draft not readable");
    require(gate2.allows("read", reader, published_article), "policy arg: published readable");
    require(gate2.allows("edit", author, draft), "policy: author can edit own draft");
    require(!gate2.allows("edit", reader, draft), "policy: non-author cannot edit");

    std::cout << "  policy: 11 assertions passed\n";
}

// ---- Multiple policies on same gate ----------------------------------------
void test_multiple_policies() {
    caramel::auth::Gate<User> gate;
    gate.policy<PostPolicy>();
    gate.policy<ArticlePolicy>(false);

    User user{1};
    Post post{1, "P"};
    Article art{1, true};

    require(gate.allows("update", user, post), "post policy update works");
    require(gate.allows("edit", user, art), "article policy edit works");
    require(gate.has("update") && gate.has("edit"), "both abilities registered");

    std::cout << "  multiple policies: 3 assertions passed\n";
}

// ---- AuthorizationException message ----------------------------------------
void test_exception_message() {
    caramel::auth::Gate<User> gate;
    gate.define("fly", [](const User &) { return false; });
    User user{1};
    try {
        gate.authorize("fly", user);
        require(false, "should have thrown");
    } catch (const caramel::auth::AuthorizationException &e) {
        std::string msg = e.what();
        require(msg.find("fly") != std::string::npos, "exception mentions ability name");
        require(msg.find("unauthorized") != std::string::npos, "exception says unauthorized");
    }
    std::cout << "  exception message: 2 assertions passed\n";
}

} // namespace

int main() {
    try {
        test_basic();
        test_authorize();
        test_before_hook();
        test_after_hook();
        test_hook_ordering();
        test_inspection();
        test_undefined_ability();
        test_policy();
        test_multiple_policies();
        test_exception_message();
        std::cout << "authorization: all 55 assertions passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
