#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <caramel/database/scopes.hpp>
#include <iostream>
#include <string>

using namespace caramel;
using namespace caramel::db;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Domain model: Article with soft deletes
// ---------------------------------------------------------------------------
struct Article : Model<Article>, SoftDeletes<Article> {
    static std::string table() { return "articles"; }
    std::string title() const { return string("title"); }
    void set_title(const std::string &v) { fill("title", Value{v}); }
};

// ---------------------------------------------------------------------------
// Domain model: Post for observer tests
// ---------------------------------------------------------------------------
struct Post : Model<Post> {
    static std::string table() { return "posts"; }
    std::string title() const { return string("title"); }
    void set_title(const std::string &v) { fill("title", Value{v}); }
};

// ---------------------------------------------------------------------------
// DB setup
// ---------------------------------------------------------------------------
static Connection make_conn() {
    Connection conn(":memory:");
    Schema::create(conn, "articles", [](Blueprint &t) {
        t.id();
        t.string("title");
        t.string("deleted_at").nullable();
    });
    Schema::create(conn, "posts", [](Blueprint &t) {
        t.id();
        t.string("title");
    });
    return conn;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void test_soft_delete_basic() {
    std::cout << "--- SoftDeletes: soft_delete / is_trashed ---\n";
    Connection conn = make_conn();

    Article a; a.set_title("hello"); a.save(conn);
    require(!a.is_trashed(), "not trashed before soft_delete");

    a.soft_delete(conn);
    require(a.is_trashed(), "is_trashed after soft_delete");
}

static void test_soft_delete_restore() {
    std::cout << "--- SoftDeletes: restore ---\n";
    Connection conn = make_conn();

    Article a; a.set_title("restore me"); a.save(conn);
    a.soft_delete(conn);
    require(a.is_trashed(), "trashed after soft_delete");

    a.restore(conn);
    require(!a.is_trashed(), "not trashed after restore");
}

static void test_scoped_query_excludes_deleted() {
    std::cout << "--- SoftDeletes::scoped_query excludes deleted ---\n";
    Connection conn = make_conn();

    Article a1; a1.set_title("active"); a1.save(conn);
    Article a2; a2.set_title("deleted"); a2.save(conn);
    a2.soft_delete(conn);

    // scoped_query uses "deleted_at IS NULL"
    auto results = Article::scoped_query(conn).get();
    require(results.size() == 1,            "scoped_query: 1 active");
    require(results[0].title() == "active", "scoped_query: correct title");
}

static void test_query_with_trashed() {
    std::cout << "--- SoftDeletes::query_with_trashed ---\n";
    Connection conn = make_conn();

    Article a1; a1.set_title("active"); a1.save(conn);
    Article a2; a2.set_title("gone"); a2.save(conn);
    a2.soft_delete(conn);

    auto all = Article::query_with_trashed(conn).get();
    require(all.size() == 2, "query_with_trashed: 2 rows");
}

static void test_query_only_trashed() {
    std::cout << "--- SoftDeletes::query_only_trashed ---\n";
    Connection conn = make_conn();

    Article a1; a1.set_title("active"); a1.save(conn);
    Article a2; a2.set_title("gone"); a2.save(conn);
    Article a3; a3.set_title("also gone"); a3.save(conn);
    a2.soft_delete(conn);
    a3.soft_delete(conn);

    auto trashed = Article::query_only_trashed(conn).get();
    require(trashed.size() == 2, "query_only_trashed: 2 rows");
}

static void test_soft_delete_not_persisted_throws() {
    std::cout << "--- SoftDeletes: soft_delete on new model throws ---\n";
    Connection conn = make_conn();
    Article a; a.set_title("not saved");
    bool threw = false;
    try { a.soft_delete(conn); } catch (const std::logic_error &) { threw = true; }
    require(threw, "soft_delete on non-persisted throws");
}

static void test_observer_creating_created() {
    std::cout << "--- ObserverBus: creating/created hooks ---\n";
    ObserverBus<Post>::clear_all();

    int creating_count = 0, created_count = 0;
    std::string last_title;

    ObserverBus<Post>::on_creating([&](Post &p) {
        ++creating_count;
        last_title = p.title();
    });
    ObserverBus<Post>::on_created([&](Post &p) {
        ++created_count;
        (void)p;
    });

    Connection conn = make_conn();
    Post p; p.set_title("Observer Post");

    // Manually fire hooks (in a real integration they'd be fired by save())
    ObserverBus<Post>::fire_creating(p);
    p.save(conn);
    ObserverBus<Post>::fire_created(p);

    require(creating_count == 1,             "creating hook fired once");
    require(last_title == "Observer Post",   "creating hook received model");
    require(created_count == 1,              "created hook fired once");

    ObserverBus<Post>::clear_all();
}

static void test_observer_multiple_hooks() {
    std::cout << "--- ObserverBus: multiple hooks per event ---\n";
    ObserverBus<Post>::clear_all();

    int count = 0;
    ObserverBus<Post>::on_creating([&](Post &) { ++count; });
    ObserverBus<Post>::on_creating([&](Post &) { ++count; });
    ObserverBus<Post>::on_creating([&](Post &) { ++count; });

    Connection conn = make_conn();
    Post p; p.set_title("multi");
    ObserverBus<Post>::fire_creating(p);
    require(count == 3, "all 3 creating hooks fired");

    ObserverBus<Post>::clear_all();
}

static void test_observer_clear() {
    std::cout << "--- ObserverBus: clear_all ---\n";
    ObserverBus<Post>::clear_all();
    int count = 0;
    ObserverBus<Post>::on_created([&](Post &) { ++count; });
    ObserverBus<Post>::clear_all();

    Connection conn = make_conn();
    Post p; p.set_title("cleared");
    ObserverBus<Post>::fire_created(p);
    require(count == 0, "cleared: no hooks fire");
}

static void test_observer_updating_updated() {
    std::cout << "--- ObserverBus: updating/updated hooks ---\n";
    ObserverBus<Post>::clear_all();
    int updating = 0, updated = 0;
    ObserverBus<Post>::on_updating([&](Post &) { ++updating; });
    ObserverBus<Post>::on_updated ([&](Post &) { ++updated;  });

    Connection conn = make_conn();
    Post p; p.set_title("original"); p.save(conn);
    p.set_title("modified");
    ObserverBus<Post>::fire_updating(p);
    p.save(conn);
    ObserverBus<Post>::fire_updated(p);
    require(updating == 1, "updating hook fired");
    require(updated  == 1, "updated hook fired");

    ObserverBus<Post>::clear_all();
}

static void test_observer_deleting_deleted() {
    std::cout << "--- ObserverBus: deleting/deleted hooks ---\n";
    ObserverBus<Post>::clear_all();
    int deleting = 0, deleted = 0;
    ObserverBus<Post>::on_deleting([&](Post &) { ++deleting; });
    ObserverBus<Post>::on_deleted ([&](Post &) { ++deleted;  });

    Connection conn = make_conn();
    Post p; p.set_title("to delete"); p.save(conn);
    ObserverBus<Post>::fire_deleting(p);
    p.delete_(conn);
    ObserverBus<Post>::fire_deleted(p);
    require(deleting == 1, "deleting hook fired");
    require(deleted  == 1, "deleted hook fired");

    ObserverBus<Post>::clear_all();
}

static void test_observer_isolation() {
    std::cout << "--- ObserverBus: per-type isolation ---\n";
    ObserverBus<Post>::clear_all();
    ObserverBus<Article>::clear_all();

    int post_count = 0, article_count = 0;
    ObserverBus<Post>::on_creating([&](Post &) { ++post_count; });
    ObserverBus<Article>::on_creating([&](Article &) { ++article_count; });

    Connection conn = make_conn();
    Post p; p.set_title("p"); ObserverBus<Post>::fire_creating(p);
    Post p2; p2.set_title("p2"); ObserverBus<Post>::fire_creating(p2);

    require(post_count == 2,    "post observer fired 2×");
    require(article_count == 0, "article observer not fired");

    ObserverBus<Post>::clear_all();
    ObserverBus<Article>::clear_all();
}

static void test_scoped_model_builder() {
    std::cout << "--- ScopedModelBuilder ---\n";
    Connection conn = make_conn();

    Post p1; p1.set_title("aaa"); p1.save(conn);
    Post p2; p2.set_title("bbb"); p2.save(conn);
    Post p3; p3.set_title("ccc"); p3.save(conn);

    // Use scoped builder with an inline scope function
    auto results = ScopedModelBuilder<Post>(Post::query(conn))
        .apply([](ModelBuilder<Post> &qb) {
            qb.order_by("title", true).limit(2);
        })
        .get();

    require(results.size() == 2,            "scoped builder: 2 results (limit)");
    require(results[0].title() == "aaa",    "scoped builder: order preserved");
    require(results[1].title() == "bbb",    "scoped builder: second result");
}

int main() {
    test_soft_delete_basic();
    test_soft_delete_restore();
    test_scoped_query_excludes_deleted();
    test_query_with_trashed();
    test_query_only_trashed();
    test_soft_delete_not_persisted_throws();
    test_observer_creating_created();
    test_observer_multiple_hooks();
    test_observer_clear();
    test_observer_updating_updated();
    test_observer_deleting_deleted();
    test_observer_isolation();
    test_scoped_model_builder();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
