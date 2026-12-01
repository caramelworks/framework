#include <caramel/database/connection.hpp>
#include <caramel/database/factory.hpp>
#include <caramel/database/model.hpp>
#include <caramel/database/schema.hpp>
#include <cassert>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

using namespace caramel::db;

// -------------------------------------------------------------------------
// Helpers
// -------------------------------------------------------------------------
static int passed = 0;
static int failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// -------------------------------------------------------------------------
// Minimal models
// -------------------------------------------------------------------------
struct User : Model<User> {
    static std::string table() { return "users"; }

    std::string name()  const { return string("name"); }
    std::string email() const { return string("email"); }
    int64_t     age()   const { return integer("age"); }
    std::string role()  const { return string("role"); }
};

struct Post : Model<Post> {
    static std::string table() { return "posts"; }

    std::string title()   const { return string("title"); }
    int64_t     user_id() const { return integer("user_id"); }
};

static Connection make_conn() {
    Connection conn(":memory:");
    Schema::create(conn, "users", [](Blueprint &t) {
        t.id();
        t.string("name");
        t.string("email");
        t.integer("age").nullable();
        t.string("role").nullable();
    });
    Schema::create(conn, "posts", [](Blueprint &t) {
        t.id();
        t.string("title");
        t.integer("user_id");
    });
    return conn;
}

// -------------------------------------------------------------------------
// Factories
// -------------------------------------------------------------------------
class UserFactory : public Factory<User> {
  public:
    Attrs definition() override {
        return {
            {"name",  Value{faker.name()}},
            {"email", Value{faker.email()}},
            {"age",   Value{faker.number_between(18, 80)}},
            {"role",  Value{std::string{"user"}}},
        };
    }
};

class PostFactory : public Factory<Post> {
  public:
    explicit PostFactory(int64_t user_id) : user_id_(user_id) {}

    Attrs definition() override {
        return {
            {"title",   Value{faker.sentence()}},
            {"user_id", Value{user_id_}},
        };
    }

  private:
    int64_t user_id_;
};

// A seeder that uses the factories above
class UsersTableSeeder : public Seeder {
  public:
    void run(Connection &conn) override {
        UserFactory{}.count(3).create_many(conn);
    }
};

class PostsTableSeeder : public Seeder {
  public:
    explicit PostsTableSeeder(int64_t uid) : uid_(uid) {}

    void run(Connection &conn) override {
        PostFactory{uid_}.count(2).create_many(conn);
    }

  private:
    int64_t uid_;
};

class DatabaseSeeder : public Seeder {
  public:
    void run(Connection &conn) override {
        call<UsersTableSeeder>(conn);
    }
};

// -------------------------------------------------------------------------
// Tests
// -------------------------------------------------------------------------
static void test_make_single() {
    std::cout << "--- make single (unsaved) ---\n";
    User u = UserFactory{}.make();
    require(!u.exists(), "make: not persisted");
    require(!u.name().empty(), "make: name set");
    require(!u.email().empty(), "make: email set");
    require(u.age() >= 18 && u.age() <= 80, "make: age in range");
    require(u.role() == "user", "make: default role");
}

static void test_create_single() {
    std::cout << "--- create single (persisted) ---\n";
    Connection conn = make_conn();
    User u = UserFactory{}.create(conn);
    require(u.exists(), "create: persisted");
    require(u.id() > 0, "create: auto-increment id set");
    // Reload from DB
    auto fresh = User::find(conn, u.id());
    require(fresh.has_value(), "create: found in DB");
    require(fresh->name() == u.name(), "create: name matches DB");
}

static void test_state_override() {
    std::cout << "--- state override ---\n";
    Connection conn = make_conn();
    User admin = UserFactory{}
        .state({{"role", Value{std::string{"admin"}}}})
        .create(conn);
    require(admin.role() == "admin", "state: role overridden to admin");
    require(!admin.name().empty(), "state: other attrs from definition");
}

static void test_make_many() {
    std::cout << "--- make_many ---\n";
    auto users = UserFactory{}.make_many(5);
    require(users.size() == 5, "make_many: returns 5");
    for (const auto &u : users)
        require(!u.exists(), "make_many: none persisted");
}

static void test_create_many() {
    std::cout << "--- create_many via count ---\n";
    Connection conn = make_conn();
    auto users = UserFactory{}.count(4).create_many(conn);
    require(users.size() == 4, "create_many: 4 users created");
    // All have distinct ids
    std::unordered_set<int64_t> ids;
    for (const auto &u : users) {
        require(u.exists(), "create_many: each persisted");
        ids.insert(u.id());
    }
    require(ids.size() == 4, "create_many: distinct ids");
}

static void test_create_many_explicit_n() {
    std::cout << "--- create_many explicit n ---\n";
    Connection conn = make_conn();
    auto users = UserFactory{}.create_many(conn, 3);
    require(users.size() == 3, "create_many(n): returns 3");
}

static void test_sequence() {
    std::cout << "--- sequence ---\n";
    UserFactory f;
    f.sequence([](int64_t i) -> Factory<User>::Attrs {
        return {{"name", Value{"User " + std::to_string(i)}}};
    });
    auto u1 = f.make();
    auto u2 = f.make();
    auto u3 = f.make();
    require(u1.name() == "User 1", "sequence: first name");
    require(u2.name() == "User 2", "sequence: second name");
    require(u3.name() == "User 3", "sequence: third name");
}

static void test_state_and_sequence_priority() {
    std::cout << "--- state overrides sequence ---\n";
    UserFactory f;
    f.sequence([](int64_t i) -> Factory<User>::Attrs {
        return {{"name", Value{"Seq " + std::to_string(i)}}};
    });
    f.state({{"name", Value{std::string{"Explicit"}}}});
    User u = f.make();
    // state should win over sequence
    require(u.name() == "Explicit", "state beats sequence");
}

static void test_post_factory() {
    std::cout << "--- factory with constructor arg ---\n";
    Connection conn = make_conn();
    User owner = UserFactory{}.create(conn);
    Post p = PostFactory{owner.id()}.create(conn);
    require(p.exists(), "post: persisted");
    require(p.user_id() == owner.id(), "post: correct user_id");
    require(!p.title().empty(), "post: title set");
}

static void test_seeder_basic() {
    std::cout << "--- seeder basic ---\n";
    Connection conn = make_conn();
    UsersTableSeeder{}.run(conn);
    int64_t cnt = User::query(conn).count();
    require(cnt == 3, "seeder: inserts 3 users");
}

static void test_seeder_call() {
    std::cout << "--- seeder call<> ---\n";
    Connection conn = make_conn();
    DatabaseSeeder{}.run(conn);
    int64_t cnt = User::query(conn).count();
    require(cnt == 3, "DatabaseSeeder via call<>: 3 users");
}

static void test_seeder_posts() {
    std::cout << "--- seeder posts ---\n";
    Connection conn = make_conn();
    User owner = UserFactory{}.create(conn);
    PostsTableSeeder{owner.id()}.run(conn);
    int64_t cnt = Post::query(conn).count();
    require(cnt == 2, "post seeder: 2 posts");
    auto posts = Post::query(conn).get();
    for (const auto &p : posts)
        require(p.user_id() == owner.id(), "post seeder: correct owner");
}

static void test_faker_uniqueness() {
    std::cout << "--- faker generates varied emails ---\n";
    Faker f;
    std::unordered_set<std::string> emails;
    for (int i = 0; i < 20; ++i)
        emails.insert(f.email());
    require(emails.size() > 5, "faker: at least 6 distinct emails in 20");
}

static void test_faker_uuid() {
    std::cout << "--- faker uuid ---\n";
    Faker f;
    std::string u1 = f.uuid();
    std::string u2 = f.uuid();
    require(u1.size() == 36, "faker uuid: length 36");
    require(u1 != u2, "faker uuid: distinct");
}

static void test_make_many_zero() {
    std::cout << "--- make_many(0) is empty ---\n";
    auto v = UserFactory{}.make_many(0);
    require(v.empty(), "make_many(0): empty");
}

// -------------------------------------------------------------------------
// Main
// -------------------------------------------------------------------------
int main() {
    test_make_single();
    test_create_single();
    test_state_override();
    test_make_many();
    test_create_many();
    test_create_many_explicit_n();
    test_sequence();
    test_state_and_sequence_priority();
    test_post_factory();
    test_seeder_basic();
    test_seeder_call();
    test_seeder_posts();
    test_faker_uniqueness();
    test_faker_uuid();
    test_make_many_zero();

    std::cout << "\n" << passed << " passed, " << failed << " failed.\n";
    return failed == 0 ? 0 : 1;
}
