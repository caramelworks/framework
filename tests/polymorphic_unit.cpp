// tests/polymorphic_unit.cpp — Polymorphic relationships and has_many_through
//
// Covers:
//   morph_one, morph_many, morph_to, morph_to_many
//   has_many_through, has_one_through
//   eager_load_morph_many

#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/database/migration.hpp>
#include <caramel/database/relations.hpp>
#include <iostream>
#include <string>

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

struct Video : Model<Video> {
    static std::string table() { return "videos"; }
    std::string name() const { return string("name"); }
    void set_name(const std::string &v) { fill("name", Value{v}); }
};

struct Comment : Model<Comment> {
    static std::string table() { return "comments"; }
    std::string body() const { return string("body"); }
    void set_body(const std::string &v) { fill("body", Value{v}); }
    void set_commentable_type(const std::string &v) { fill("commentable_type", Value{v}); }
    void set_commentable_id(int64_t v) { fill("commentable_id", Value{v}); }
};

struct Tag : Model<Tag> {
    static std::string table() { return "tags"; }
    std::string name() const { return string("name"); }
    void set_name(const std::string &v) { fill("name", Value{v}); }
};

// For has_many_through: Country -> Users -> Posts
struct Country : Model<Country> {
    static std::string table() { return "countries"; }
    std::string code() const { return string("code"); }
    void set_code(const std::string &v) { fill("code", Value{v}); }
};

struct User : Model<User> {
    static std::string table() { return "users"; }
    std::string name() const { return string("name"); }
    void set_name(const std::string &v) { fill("name", Value{v}); }
    void set_country_id(int64_t id) { fill("country_id", Value{id}); }
};

struct Article : Model<Article> {
    static std::string table() { return "articles"; }
    std::string title() const { return string("title"); }
    void set_title(const std::string &v) { fill("title", Value{v}); }
    void set_user_id(int64_t id) { fill("user_id", Value{id}); }
};

// ---------------------------------------------------------------------------
// DB setup
// ---------------------------------------------------------------------------
static Connection make_conn() {
    Connection conn(":memory:");

    Schema::create(conn, "posts", [](Blueprint &t) {
        t.id(); t.string("title");
    });
    Schema::create(conn, "videos", [](Blueprint &t) {
        t.id(); t.string("name");
    });
    Schema::create(conn, "comments", [](Blueprint &t) {
        t.id();
        t.string("body");
        t.string("commentable_type");
        t.integer("commentable_id");
    });
    Schema::create(conn, "tags", [](Blueprint &t) {
        t.id(); t.string("name");
    });
    // Polymorphic pivot: taggables
    conn.execute("CREATE TABLE taggables (tag_id INTEGER, taggable_type TEXT, taggable_id INTEGER)");

    // has_many_through tables
    Schema::create(conn, "countries", [](Blueprint &t) {
        t.id(); t.string("code");
    });
    Schema::create(conn, "users", [](Blueprint &t) {
        t.id(); t.string("name"); t.integer("country_id");
    });
    Schema::create(conn, "articles", [](Blueprint &t) {
        t.id(); t.string("title"); t.integer("user_id");
    });

    return conn;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_morph_many_one(Connection &conn) {
    Post p; p.set_title("Post A"); p.save(conn);
    Video v; v.set_name("Video X"); v.save(conn);

    Comment c1; c1.set_body("Hello post");
    c1.set_commentable_type("posts"); c1.set_commentable_id(p.id()); c1.save(conn);

    Comment c2; c2.set_body("World post");
    c2.set_commentable_type("posts"); c2.set_commentable_id(p.id()); c2.save(conn);

    Comment c3; c3.set_body("Hello video");
    c3.set_commentable_type("videos"); c3.set_commentable_id(v.id()); c3.save(conn);

    // morph_many on Post
    auto post_comments = rel::morph_many<Comment>(conn, p, "commentable");
    require(post_comments.size() == 2, "morph_many: post has 2 comments");

    // morph_many on Video
    auto video_comments = rel::morph_many<Comment>(conn, v, "commentable");
    require(video_comments.size() == 1, "morph_many: video has 1 comment");
    require(video_comments[0].body() == "Hello video", "morph_many: video comment body correct");

    // morph_one on Post
    auto first_comment = rel::morph_one<Comment>(conn, p, "commentable");
    require(first_comment.has_value(), "morph_one: returns a comment for post");

    // morph_one on empty type
    Post p2; p2.set_title("Empty Post"); p2.save(conn);
    auto no_comment = rel::morph_one<Comment>(conn, p2, "commentable");
    require(!no_comment.has_value(), "morph_one: returns nullopt when no comments");
}

static void test_morph_to(Connection &conn) {
    // Load existing post and video from their ids
    auto posts = Post::query(conn).get();
    auto videos = Video::query(conn).get();
    require(!posts.empty(), "morph_to setup: posts exist");
    require(!videos.empty(), "morph_to setup: videos exist");

    // Get comments
    auto post_cmts = rel::morph_many<Comment>(conn, posts[0], "commentable");
    require(!post_cmts.empty(), "morph_to setup: post comments exist");

    // morph_to Post from comment
    auto owner_post = rel::morph_to<Post>(conn, post_cmts[0], "commentable");
    require(owner_post.has_value(), "morph_to: resolves post owner");
    require(owner_post->title() == "Post A", "morph_to: post title correct");

    // morph_to Video from post comment (type mismatch)
    auto not_video = rel::morph_to<Video>(conn, post_cmts[0], "commentable");
    require(!not_video.has_value(), "morph_to: returns nullopt on type mismatch");

    // morph_to Video from video comment
    auto video_cmts = rel::morph_many<Comment>(conn, videos[0], "commentable");
    require(!video_cmts.empty(), "morph_to setup: video comments exist");
    auto owner_video = rel::morph_to<Video>(conn, video_cmts[0], "commentable");
    require(owner_video.has_value(), "morph_to: resolves video owner");
    require(owner_video->name() == "Video X", "morph_to: video name correct");
}

static void test_morph_to_many(Connection &conn) {
    auto posts = Post::query(conn).get();
    require(!posts.empty(), "morph_to_many setup: posts exist");
    auto &p = posts[0];

    // Create tags and pivot entries
    Tag t1; t1.set_name("cpp"); t1.save(conn);
    Tag t2; t2.set_name("web"); t2.save(conn);

    conn.execute("INSERT INTO taggables (tag_id, taggable_type, taggable_id) VALUES (?,?,?)",
                 {Value{t1.id()}, Value{std::string("posts")}, Value{p.id()}});
    conn.execute("INSERT INTO taggables (tag_id, taggable_type, taggable_id) VALUES (?,?,?)",
                 {Value{t2.id()}, Value{std::string("posts")}, Value{p.id()}});

    auto tags = rel::morph_to_many<Tag>(conn, p, "taggables", "taggable", "tag_id");
    require(tags.size() == 2, "morph_to_many: post has 2 tags");
    bool has_cpp = false, has_web = false;
    for (auto &t : tags) {
        if (t.name() == "cpp") has_cpp = true;
        if (t.name() == "web") has_web = true;
    }
    require(has_cpp && has_web, "morph_to_many: correct tag names");
}

static void test_eager_load_morph_many(Connection &conn) {
    auto posts = Post::query(conn).get();
    require(posts.size() >= 2, "eager_morph setup: at least 2 posts");

    auto map = rel::eager_load_morph_many<Comment>(conn, posts, "commentable");
    // Post 0 should have 2 comments, Post 1 (empty) should have 0
    require(map.count(posts[0].id()) > 0, "eager_morph: post 0 in map");
    require(map[posts[0].id()].size() == 2, "eager_morph: post 0 has 2 comments");
}

static void test_has_many_through() {
    Connection conn(":memory:");

    Schema::create(conn, "countries", [](Blueprint &t) { t.id(); t.string("code"); });
    Schema::create(conn, "users", [](Blueprint &t) {
        t.id(); t.string("name"); t.integer("country_id");
    });
    Schema::create(conn, "articles", [](Blueprint &t) {
        t.id(); t.string("title"); t.integer("user_id");
    });

    Country ca; ca.set_code("CA"); ca.save(conn);
    Country uk; uk.set_code("UK"); uk.save(conn);

    User u1; u1.set_name("Alice"); u1.set_country_id(ca.id()); u1.save(conn);
    User u2; u2.set_name("Bob");   u2.set_country_id(ca.id()); u2.save(conn);
    User u3; u3.set_name("Carol"); u3.set_country_id(uk.id()); u3.save(conn);

    Article a1; a1.set_title("A1"); a1.set_user_id(u1.id()); a1.save(conn);
    Article a2; a2.set_title("A2"); a2.set_user_id(u1.id()); a2.save(conn);
    Article a3; a3.set_title("A3"); a3.set_user_id(u2.id()); a3.save(conn);
    Article a4; a4.set_title("UK1"); a4.set_user_id(u3.id()); a4.save(conn);

    // Country has many Articles through Users
    auto ca_articles = rel::has_many_through<Article, User>(conn, ca, "country_id", "user_id");
    require(ca_articles.size() == 3, "has_many_through: CA has 3 articles");

    auto uk_articles = rel::has_many_through<Article, User>(conn, uk, "country_id", "user_id");
    require(uk_articles.size() == 1, "has_many_through: UK has 1 article");
    require(uk_articles[0].title() == "UK1", "has_many_through: UK article title correct");

    // has_one_through
    auto first = rel::has_one_through<Article, User>(conn, ca, "country_id", "user_id");
    require(first.has_value(), "has_one_through: returns first article for CA");

    // Country with no users -> empty
    Country au; au.set_code("AU"); au.save(conn);
    auto au_articles = rel::has_many_through<Article, User>(conn, au, "country_id", "user_id");
    require(au_articles.empty(), "has_many_through: AU has 0 articles");

    auto au_one = rel::has_one_through<Article, User>(conn, au, "country_id", "user_id");
    require(!au_one.has_value(), "has_one_through: returns nullopt for AU");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== Polymorphic relationship tests ===\n";

    Connection conn = make_conn();

    test_morph_many_one(conn);
    test_morph_to(conn);
    test_morph_to_many(conn);
    test_eager_load_morph_many(conn);
    test_has_many_through();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
