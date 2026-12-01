#pragma once
#include <caramel/database/connection.hpp>
#include <caramel/database/model.hpp>
#include <caramel/support/str.hpp>
#include <functional>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel::db {

// ---------------------------------------------------------------------------
// Faker: minimal data generator for factories.
// Seeds from std::random_device; each Factory instance has its own Faker.
// ---------------------------------------------------------------------------
class Faker {
  public:
    Faker() : rng_(std::random_device{}()) {}

    // Personal
    std::string first_name() { return pick(first_names_); }
    std::string last_name()  { return pick(last_names_); }
    std::string name()       { return first_name() + " " + last_name(); }

    // Internet
    std::string email() {
        return str::lower(str::replace_all(first_name(), " ", "")) +
               "." + std::to_string(number_between(1, 9999)) +
               "@example.com";
    }
    std::string username() {
        return str::lower(first_name()) + std::to_string(number_between(1, 999));
    }
    std::string uuid() { return caramel::str::uuid4(); }

    // Text
    std::string word()     { return pick(words_); }
    std::string sentence() {
        return str::upper(word().substr(0, 1)) + word().substr(1) +
               " " + word() + " " + word() + ".";
    }
    std::string paragraph() {
        return sentence() + " " + sentence() + " " + sentence();
    }

    // Numbers
    int64_t number_between(int64_t min_val, int64_t max_val) {
        std::uniform_int_distribution<int64_t> d(min_val, max_val);
        return d(rng_);
    }
    double real_between(double min_val, double max_val) {
        std::uniform_real_distribution<double> d(min_val, max_val);
        return d(rng_);
    }
    bool boolean() { return number_between(0, 1) == 1; }

    // Date helpers (ISO 8601 strings)
    std::string date_this_year() {
        int m = static_cast<int>(number_between(1, 12));
        int d = static_cast<int>(number_between(1, 28));
        char buf[12];
        std::snprintf(buf, sizeof(buf), "2026-%02d-%02d", m, d);
        return buf;
    }

  private:
    std::mt19937_64 rng_;

    // Small representative pools (sufficient for seeding/testing)
    static constexpr const char *first_names_[] = {
        "Alice", "Bob", "Carol", "Dave", "Eve", "Frank", "Grace",
        "Hank", "Iris", "Jack", "Karen", "Leo", "Mia", "Nora", "Oscar"};
    static constexpr const char *last_names_[] = {
        "Smith", "Jones", "Brown", "Taylor", "Wilson", "Moore",
        "Martin", "Anderson", "Thomas", "Jackson"};
    static constexpr const char *words_[] = {
        "apple", "banana", "cherry", "date", "elderberry", "fig",
        "grape", "honeydew", "kiwi", "lemon", "mango", "nectarine",
        "orange", "papaya", "quince", "raspberry", "strawberry"};

    template <std::size_t N>
    const char *pick(const char *const (&arr)[N]) {
        return arr[number_between(0, static_cast<int64_t>(N) - 1)];
    }
};

// ---------------------------------------------------------------------------
// Factory<M>: base class for model factories (Laravel-like).
//
// Subclasses override definition() to return a map of default attributes.
// Use state()/count()/sequence() to customise; call make() or create().
//
// Example:
//   class UserFactory : public Factory<User> {
//   public:
//       Attrs definition() override {
//           return {{"name", faker.name()}, {"email", faker.email()}};
//       }
//   };
//   auto user  = UserFactory{}.create(conn);
//   auto users = UserFactory{}.count(5).create_many(conn);
//   auto admin = UserFactory{}.state({{"role", Value{"admin"}}}).create(conn);
// ---------------------------------------------------------------------------
template <class M>
class Factory {
  public:
    using Attrs = std::unordered_map<std::string, Value>;

    virtual ~Factory() = default;

    // Override in subclasses: return the default attribute map.
    virtual Attrs definition() = 0;

    // ---- Configuration (fluent, mutate-in-place) -------------------------

    // Set how many models to create with create_many / make_many.
    Factory &count(int64_t n) {
        if (n < 0) throw std::invalid_argument("Factory::count must be >= 0");
        count_ = n;
        return *this;
    }

    // Merge attribute overrides on top of definition().
    Factory &state(Attrs overrides) {
        for (auto &[k, v] : overrides)
            overrides_[k] = std::move(v);
        return *this;
    }

    // Register a sequence: fn receives a 1-based counter and returns
    // an Attrs map merged on each successive call to make()/create().
    // Useful for unique values: sequence([](int i){ return {{"name", "User " + std::to_string(i)}}; })
    Factory &sequence(std::function<Attrs(int64_t)> fn) {
        sequence_fn_ = std::move(fn);
        return *this;
    }

    // ---- Single-instance creation ----------------------------------------

    // Create an unsaved model instance.
    M make() {
        M m;
        apply(m);
        return m;
    }

    // Create and persist a model instance; returns the saved model.
    M create(Connection &conn) {
        M m = make();
        m.save(conn);
        return m;
    }

    // ---- Batch creation --------------------------------------------------

    // Create `n` unsaved instances (or count_ if n == -1).
    std::vector<M> make_many(int64_t n = -1) {
        int64_t total = (n >= 0) ? n : count_;
        std::vector<M> result;
        result.reserve(static_cast<std::size_t>(total));
        for (int64_t i = 0; i < total; ++i)
            result.push_back(make());
        return result;
    }

    // Create and persist `n` instances (or count_ if n == -1).
    std::vector<M> create_many(Connection &conn, int64_t n = -1) {
        int64_t total = (n >= 0) ? n : count_;
        std::vector<M> result;
        result.reserve(static_cast<std::size_t>(total));
        for (int64_t i = 0; i < total; ++i)
            result.push_back(create(conn));
        return result;
    }

  protected:
    Faker faker;

  private:
    int64_t count_  = 1;
    int64_t seq_ctr_ = 0;
    Attrs   overrides_;
    std::optional<std::function<Attrs(int64_t)>> sequence_fn_;

    // Merge definition + sequence + overrides and apply to `m`.
    void apply(M &m) {
        Attrs attrs = definition();

        // Apply sequence if set
        if (sequence_fn_) {
            Attrs seq = (*sequence_fn_)(++seq_ctr_);
            for (auto &[k, v] : seq)
                attrs[k] = std::move(v);
        }

        // Apply state overrides last (highest priority)
        for (auto &[k, v] : overrides_)
            attrs[k] = v;

        for (auto &[k, v] : attrs)
            m.fill(k, v);
    }
};

// ---------------------------------------------------------------------------
// Seeder: base class for database seeders (Laravel-like).
//
// Subclasses override run(conn) and may call other seeders via call<S>().
//
// Example:
//   class DatabaseSeeder : public Seeder {
//   public:
//       void run(Connection &conn) override {
//           call<UserSeeder>(conn);
//           call<PostSeeder>(conn);
//       }
//   };
// ---------------------------------------------------------------------------
class Seeder {
  public:
    virtual ~Seeder() = default;

    virtual void run(Connection &conn) = 0;

    // Instantiate and run another seeder.
    template <class S>
    void call(Connection &conn) {
        static_assert(std::is_base_of_v<Seeder, S>,
                      "call<S>: S must derive from Seeder");
        S s;
        s.run(conn);
    }
};

} // namespace caramel::db
