// tests/with_count_unit.cpp — ModelBuilder::with_count and to_json_value
//
// Tests:
//   with_count<Related>(alias, fk) — batch COUNT(*) injection
//   count_related<Related>(conn, models, fk) — free function
//   Model::to_json_value() — JsonValue serialization

#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/database/migration.hpp>
#include <caramel/database/relations.hpp>
#include <caramel/support/json.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace caramel;
using namespace caramel::db;
namespace rel = caramel::db::relations;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Domain models
// ---------------------------------------------------------------------------

struct Post : Model<Post> {
    static std::string table() { return "posts"; }
    std::string title() const { return string("title"); }
    void set_title(const std::string &v) { fill("title", Value{v}); }
};

struct Comment : Model<Comment> {
    static std::string table() { return "comments"; }
    std::string body() const { return string("body"); }
    void set_body(const std::string &v) { fill("body", Value{v}); }
    void set_post_id(int64_t id) { fill("post_id", Value{id}); }
};

static Connection make_conn() {
    Connection conn(":memory:");
    Schema::create(conn, "posts", [](Blueprint &t) {
        t.id(); t.string("title");
    });
    Schema::create(conn, "comments", [](Blueprint &t) {
        t.id(); t.string("body"); t.integer("post_id");
    });
    return conn;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_with_count(Connection &conn) {
    Post::clear_global_scopes();

    Post p1; p1.set_title("Post A"); p1.save(conn);
    Post p2; p2.set_title("Post B"); p2.save(conn);
    Post p3; p3.set_title("Post C"); p3.save(conn);

    // Post A: 3 comments, Post B: 1 comment, Post C: 0 comments
    auto add_comment = [&](int64_t post_id, const char *body) {
        Comment c; c.set_body(body); c.set_post_id(post_id); c.save(conn);
    };
    add_comment(p1.id(), "c1"); add_comment(p1.id(), "c2"); add_comment(p1.id(), "c3");
    add_comment(p2.id(), "c4");

    auto posts = Post::query(conn)
        .with_count<Comment>("comments", "post_id")
        .get();

    require(posts.size() == 3, "with_count: 3 posts returned");

    // Find each post and check count
    int64_t a_count = 0, b_count = 0, c_count = 0;
    for (auto &p : posts) {
        int64_t cnt = p.integer("comments_count");
        if (p.title() == "Post A") a_count = cnt;
        if (p.title() == "Post B") b_count = cnt;
        if (p.title() == "Post C") c_count = cnt;
    }
    require(a_count == 3, "with_count: Post A has 3 comments");
    require(b_count == 1, "with_count: Post B has 1 comment");
    require(c_count == 0, "with_count: Post C has 0 comments");
}

static void test_with_count_filtered(Connection &conn) {
    // with_count on filtered query (only get active posts)
    auto posts = Post::query(conn)
        .where("title", Value{std::string("Post A")})
        .with_count<Comment>("comments", "post_id")
        .get();

    require(posts.size() == 1, "with_count filtered: 1 post");
    require(posts[0].integer("comments_count") == 3, "with_count filtered: Post A still has 3");
}

static void test_count_related(Connection &conn) {
    auto posts = Post::all(conn);
    auto counts = rel::count_related<Comment>(conn, posts, "post_id");

    require(counts.size() == 2, "count_related: map has 2 entries (Post A and B only)");

    int64_t a_id = 0, b_id = 0, c_id = 0;
    for (auto &p : posts) {
        if (p.title() == "Post A") a_id = p.id();
        if (p.title() == "Post B") b_id = p.id();
        if (p.title() == "Post C") c_id = p.id();
    }

    require(counts.count(a_id) > 0 && counts.at(a_id) == 3, "count_related: Post A = 3");
    require(counts.count(b_id) > 0 && counts.at(b_id) == 1, "count_related: Post B = 1");
    // Post C has 0 — it's not in the map (no GROUP BY entry)
    require(counts.count(c_id) == 0, "count_related: Post C not in map (0)");
}

static void test_to_json_value(Connection &conn) {
    auto posts = Post::query(conn)
        .with_count<Comment>("comments", "post_id")
        .get();
    require(!posts.empty(), "to_json_value setup: posts exist");

    auto &p = posts[0];
    auto jv = p.to_json_value();
    require(jv.is_object(), "to_json_value: returns JsonValue object");
    require(jv.has("id"),    "to_json_value: has id key");
    require(jv.has("title"), "to_json_value: has title key");
    require(jv.has("comments_count"), "to_json_value: has injected comments_count key");
    require(jv["title"].is_string(), "to_json_value: title is string");
    require(jv["id"].is_number(),    "to_json_value: id is number");
    require(jv["comments_count"].is_number(), "to_json_value: comments_count is number");

    // Verify JSON string serialization
    std::string json_str = json::serialize(jv);
    require(json_str.find("\"title\"") != std::string::npos, "to_json_value serialize: has title key");
    require(json_str.find("\"comments_count\"") != std::string::npos,
            "to_json_value serialize: has comments_count key");

    // Plain model (no with_count)
    auto plain_posts = Post::all(conn);
    auto plain_jv = plain_posts[0].to_json_value();
    require(plain_jv.is_object(), "to_json_value plain: is object");
    require(!plain_jv.has("comments_count"), "to_json_value plain: no comments_count without with_count");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== with_count and to_json_value tests ===\n";

    Connection conn = make_conn();
    test_with_count(conn);
    test_with_count_filtered(conn);
    test_count_related(conn);
    test_to_json_value(conn);

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
