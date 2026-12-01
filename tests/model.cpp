#include <caramel/database/connection.hpp>
#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

using namespace caramel::db;

static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// ---------------------------------------------------------------------------
// Minimal model definitions
// ---------------------------------------------------------------------------
struct User : Model<User> {
    static std::string table() { return "users"; }

    std::string name()  const { return string("name"); }
    std::string email() const { return string("email"); }
    int64_t     age()   const { return integer("age"); }

    void set_name(const std::string &v)  { fill("name",  Value{v}); }
    void set_email(const std::string &v) { fill("email", Value{v}); }
    void set_age(int64_t v)              { fill("age",   Value{v}); }
};

struct Post : Model<Post> {
    static std::string table()  { return "posts"; }
    static std::string pk()     { return "post_id"; }

    std::string title() const { return string("title"); }
    int64_t user_id()   const { return integer("user_id"); }

    void set_title(const std::string &v) { fill("title",   Value{v}); }
    void set_user_id(int64_t v)          { fill("user_id", Value{v}); }
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static Connection make_conn() {
    Connection conn(":memory:");
    // users table
    Schema::create(conn, "users", [](Blueprint &t) {
        t.id();
        t.string("name");
        t.string("email");
        t.integer("age").nullable();
    });
    // posts table with custom PK
    conn.execute(R"(
        CREATE TABLE posts (
            post_id INTEGER PRIMARY KEY AUTOINCREMENT,
            title   TEXT NOT NULL,
            user_id INTEGER NOT NULL
        )
    )");
    return conn;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------
static void test_exists_flag() {
    std::cout << "--- exists flag ---\n";
    User u;
    require(!u.exists(), "new model is not persisted");
}

static void test_insert_and_id() {
    std::cout << "--- insert sets id and exists ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Alice");
    u.set_email("alice@example.com");
    u.set_age(30);
    u.save(conn);
    require(u.exists(), "exists() after save");
    require(u.id() == 1, "id() == 1 after first insert");
    require(!u.is_dirty(), "not dirty after save");
}

static void test_find() {
    std::cout << "--- find ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Bob");
    u.set_email("bob@example.com");
    u.save(conn);

    auto found = User::find(conn, u.id());
    require(found.has_value(), "find returns value");
    require(found->name() == "Bob", "found name == Bob");
    require(found->email() == "bob@example.com", "found email");
    require(found->exists(), "found model exists()");

    auto missing = User::find(conn, 9999);
    require(!missing.has_value(), "find missing returns nullopt");
}

static void test_all() {
    std::cout << "--- all ---\n";
    auto conn = make_conn();
    for (const std::string &n : {"Alice", "Bob", "Charlie"}) {
        User u; u.set_name(n); u.set_email(n + "@x.com"); u.save(conn);
    }
    auto users = User::all(conn);
    require(users.size() == 3, "all() returns 3 rows");
    require(users[0].name() == "Alice", "first user is Alice");
}

static void test_dirty_tracking() {
    std::cout << "--- dirty tracking ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Alice");
    u.set_email("alice@x.com");
    u.save(conn);
    require(!u.is_dirty(), "clean after insert");

    u.set_name("Alicia");
    require(u.is_dirty(), "dirty after fill");
    require(u.is_dirty("name"), "name is dirty");
    require(!u.is_dirty("email"), "email is not dirty");
}

static void test_update() {
    std::cout << "--- update ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Alice");
    u.set_email("alice@x.com");
    u.set_age(25);
    u.save(conn);

    u.set_name("Alicia");
    u.set_age(26);
    u.save(conn);  // should UPDATE

    auto fresh = User::find(conn, u.id());
    require(fresh.has_value(), "find after update");
    require(fresh->name() == "Alicia", "updated name");
    require(fresh->age() == 26, "updated age");
    require(fresh->email() == "alice@x.com", "untouched email unchanged");
}

static void test_delete() {
    std::cout << "--- delete ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Temp");
    u.set_email("temp@x.com");
    u.save(conn);
    int64_t uid = u.id();

    u.delete_(conn);
    require(!u.exists(), "not exists after delete");
    auto gone = User::find(conn, uid);
    require(!gone.has_value(), "find returns nullopt after delete");
}

static void test_fresh() {
    std::cout << "--- fresh ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Alice");
    u.set_email("alice@x.com");
    u.save(conn);

    // Modify via raw SQL
    conn.execute("UPDATE users SET name='Updated' WHERE id=?", {u.id()});
    auto f = u.fresh(conn);
    require(f.has_value(), "fresh() returns value");
    require(f->name() == "Updated", "fresh reflects DB changes");
    // u itself is unchanged
    require(u.name() == "Alice", "original unchanged");
}

static void test_query_builder_on_model() {
    std::cout << "--- ModelBuilder query ---\n";
    auto conn = make_conn();
    User a, b, c;
    a.set_name("Alice"); a.set_email("a@x.com"); a.set_age(20); a.save(conn);
    b.set_name("Bob");   b.set_email("b@x.com"); b.set_age(30); b.save(conn);
    c.set_name("Carol"); c.set_email("c@x.com"); c.set_age(25); c.save(conn);

    auto adults = User::query(conn).where("age", Value{int64_t(25)}).get();
    require(adults.size() == 1, "where age=25 returns 1");
    require(adults[0].name() == "Carol", "where age=25 is Carol");

    auto ordered = User::query(conn).order_by("age", true).get();
    require(ordered[0].age() == 20, "order_by ASC first is Alice(20)");
    require(ordered[2].age() == 30, "order_by ASC last is Bob(30)");

    int64_t cnt = User::query(conn).count();
    require(cnt == 3, "count() == 3");

    bool any = User::query(conn).where("name", Value{std::string("Bob")}).exists();
    require(any, "exists() Bob");
}

static void test_custom_pk() {
    std::cout << "--- custom pk ---\n";
    auto conn = make_conn();
    Post p;
    p.set_title("Hello World");
    p.set_user_id(1);
    p.save(conn);

    require(p.exists(), "post exists after save");
    require(p.id() == 1, "post id == 1");

    auto found = Post::find(conn, 1);
    require(found.has_value(), "Post::find(1)");
    require(found->title() == "Hello World", "post title");
}

static void test_no_dirty_no_update() {
    std::cout << "--- no dirty no UPDATE ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("Alice"); u.set_email("alice@x.com"); u.save(conn);

    // save() with nothing dirty should be a no-op
    u.save(conn);
    require(true, "save() with no dirty changes does not throw");
}

static void test_null_attribute() {
    std::cout << "--- null attribute ---\n";
    auto conn = make_conn();
    User u;
    u.set_name("NullAge"); u.set_email("n@x.com");
    // age not set => null
    u.save(conn);

    auto f = User::find(conn, u.id());
    require(f.has_value(), "null-age user found");
    require(f->age() == 0, "null age returns default 0");
}

static void test_model_create() {
    std::cout << "--- Model::create ---\n";
    auto conn = make_conn();
    auto u = User::create(conn, {{"name", Value{std::string("Alice")}},
                                 {"email", Value{std::string("alice@x.com")}},
                                 {"age",   Value{int64_t(25)}}});
    require(u.exists(),         "created model exists");
    require(u.id() == 1,        "created model has id");
    require(u.name() == "Alice","created model name");
    require(u.age() == 25,      "created model age");
}

static void test_first_or_create() {
    std::cout << "--- Model::first_or_create ---\n";
    auto conn = make_conn();
    // First call: creates
    auto u1 = User::first_or_create(conn,
        {{"name", Value{std::string("Bob")}}, {"email", Value{std::string("bob@x.com")}}});
    require(u1.exists(),       "first_or_create: new record persisted");
    require(u1.id() == 1,      "first_or_create: id assigned");

    // Second call with same attrs: finds existing
    auto u2 = User::first_or_create(conn,
        {{"name", Value{std::string("Bob")}}, {"email", Value{std::string("bob@x.com")}}});
    require(u2.id() == u1.id(),"first_or_create: same id returned");

    // Verify only 1 row in DB
    auto all = User::all(conn);
    require(all.size() == 1,   "first_or_create: only 1 row total");
}

static void test_first_or_new() {
    std::cout << "--- Model::first_or_new ---\n";
    auto conn = make_conn();
    // first_or_new on empty DB: returns unpersisted model
    auto u = User::first_or_new(conn,
        {{"name", Value{std::string("Carol")}}, {"email", Value{std::string("c@x.com")}}});
    require(!u.exists(),       "first_or_new: not persisted");
    require(u.name() == "Carol","first_or_new: attrs set");

    // Insert manually, then first_or_new finds it
    u.save(conn);
    auto u2 = User::first_or_new(conn,
        {{"name", Value{std::string("Carol")}}, {"email", Value{std::string("c@x.com")}}});
    require(u2.exists(),       "first_or_new: found existing");
    require(u2.id() == u.id(), "first_or_new: same id");
}

static void test_update_or_create() {
    std::cout << "--- Model::update_or_create ---\n";
    auto conn = make_conn();
    // Create via update_or_create
    auto u1 = User::update_or_create(conn,
        {{"email", Value{std::string("d@x.com")}}},
        {{"name", Value{std::string("Dave")}}, {"age", Value{int64_t(40)}}});
    require(u1.exists(),         "update_or_create: created");
    require(u1.name() == "Dave", "update_or_create: name set");
    require(u1.age() == 40,      "update_or_create: age set");

    // Update the existing record
    auto u2 = User::update_or_create(conn,
        {{"email", Value{std::string("d@x.com")}}},
        {{"name", Value{std::string("David")}}, {"age", Value{int64_t(41)}}});
    require(u2.id() == u1.id(),   "update_or_create: same id");
    require(u2.name() == "David", "update_or_create: name updated");
    require(u2.age() == 41,       "update_or_create: age updated");

    // Verify only 1 row
    require(User::all(conn).size() == 1, "update_or_create: only 1 row");
}

static void test_manual_transaction() {
    std::cout << "--- manual transaction ---\n";
    auto conn = make_conn();

    // Commit path
    conn.begin_transaction();
    User u; u.set_name("TxUser"); u.set_email("tx@x.com"); u.save(conn);
    conn.commit_transaction();
    require(User::all(conn).size() == 1, "committed row visible");

    // Rollback path
    conn.begin_transaction();
    User u2; u2.set_name("Rollback"); u2.set_email("r@x.com"); u2.save(conn);
    conn.rollback_transaction();
    require(User::all(conn).size() == 1, "rolled-back row not visible");

    // Savepoint: nested commit
    conn.begin_transaction();
    User u3; u3.set_name("SP"); u3.set_email("sp@x.com"); u3.save(conn);
    conn.savepoint("sp1");
    User u4; u4.set_name("SP2"); u4.set_email("sp2@x.com"); u4.save(conn);
    conn.release_savepoint("sp1");  // commit nested
    conn.commit_transaction();
    require(User::all(conn).size() == 3, "savepoint commit: both rows visible");

    // Savepoint: nested rollback
    auto conn2 = make_conn();
    conn2.begin_transaction();
    User ua; ua.set_name("A"); ua.set_email("a@sp.com"); ua.save(conn2);
    conn2.savepoint("sp2");
    User ub; ub.set_name("B"); ub.set_email("b@sp.com"); ub.save(conn2);
    conn2.rollback_to_savepoint("sp2");  // only B is rolled back
    conn2.commit_transaction();
    require(User::all(conn2).size() == 1, "savepoint rollback: only outer row visible");
}

int main() {
    test_exists_flag();
    test_insert_and_id();
    test_find();
    test_all();
    test_dirty_tracking();
    test_update();
    test_delete();
    test_fresh();
    test_query_builder_on_model();
    test_custom_pk();
    test_no_dirty_no_update();
    test_null_attribute();
    test_model_create();
    test_first_or_create();
    test_first_or_new();
    test_update_or_create();
    test_manual_transaction();

    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed > 0 ? 1 : 0;
}
