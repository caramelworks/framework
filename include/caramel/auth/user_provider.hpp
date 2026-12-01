#pragma once
// caramel/auth/user_provider.hpp — Authenticatable concept and user providers

#include <caramel/database/model.hpp>
#include <caramel/hashing/hash.hpp>

#include <concepts>
#include <optional>
#include <string>
#include <unordered_map>

namespace caramel::auth {

// ---------------------------------------------------------------------------
// Authenticatable concept — any type that acts as a user record
// ---------------------------------------------------------------------------
template<typename T>
concept Authenticatable = requires(const T &u) {
    { u.auth_id() }         -> std::convertible_to<std::string>;
    { u.auth_password() }   -> std::convertible_to<std::string>;
};

// ---------------------------------------------------------------------------
// UserProvider interface
// ---------------------------------------------------------------------------
template<typename User>
struct UserProvider {
    virtual ~UserProvider() = default;

    // Retrieve a user by their primary identifier (stored in session)
    virtual std::optional<User> retrieve_by_id(const std::string &id) = 0;

    // Retrieve a user by arbitrary credentials map (e.g. email -> value)
    virtual std::optional<User>
    retrieve_by_credentials(const std::unordered_map<std::string, std::string> &creds) = 0;

    // Verify credentials against a retrieved user (checks password hash)
    virtual bool validate_credentials(
        const User &user,
        const std::unordered_map<std::string, std::string> &creds) = 0;
};

// ---------------------------------------------------------------------------
// ModelUserProvider<M> — drives auth from a caramel::Model<Derived>
//
// Requirements on M:
//   M::table()           — table name
//   M::query(conn)       — returns ModelBuilder<M>
//   m.auth_id()          — returns string (the value stored in session)
//   m.auth_password()    — returns string (the stored PBKDF2 hash)
//   m.auth_identifier_name() — column name for the unique identifier
//                              (e.g. "email"), default "email"
// ---------------------------------------------------------------------------
template<typename M>
    requires Authenticatable<M>
class ModelUserProvider : public UserProvider<M> {
public:
    explicit ModelUserProvider(caramel::db::Connection &conn) : conn_(conn) {}

    std::optional<M> retrieve_by_id(const std::string &id) override {
        return M::find(conn_, std::stoll(id));
    }

    std::optional<M> retrieve_by_credentials(
        const std::unordered_map<std::string, std::string> &creds) override {
        // Find using the identifier column (usually "email")
        std::string col = identifier_column();
        auto it = creds.find(col);
        if (it == creds.end()) return std::nullopt;
        return M::query(conn_)
                 .where(col, caramel::db::Value{it->second})
                 .first();
    }

    bool validate_credentials(
        const M &user,
        const std::unordered_map<std::string, std::string> &creds) override {
        auto it = creds.find("password");
        if (it == creds.end()) return false;
        return Hash::check(it->second, user.auth_password());
    }

private:
    caramel::db::Connection &conn_;

    static std::string identifier_column() {
        if constexpr (requires { M::auth_identifier_name(); })
            return M::auth_identifier_name();
        return "email";
    }
};

// ---------------------------------------------------------------------------
// ArrayUserProvider — in-memory provider (for testing without a DB)
// ---------------------------------------------------------------------------
template<typename User>
class ArrayUserProvider : public UserProvider<User> {
public:
    using Credentials = std::unordered_map<std::string, std::string>;

    // Register a user; password should already be hashed via Hash::make()
    void add(User user) {
        users_[user.auth_id()] = std::move(user);
    }

    std::optional<User> retrieve_by_id(const std::string &id) override {
        auto it = users_.find(id);
        if (it == users_.end()) return std::nullopt;
        return it->second;
    }

    std::optional<User> retrieve_by_credentials(const Credentials &creds) override {
        auto email_it = creds.find("email");
        if (email_it == creds.end()) return std::nullopt;
        for (const auto &[id, user] : users_) {
            if (user.email() == email_it->second)
                return user;
        }
        return std::nullopt;
    }

    bool validate_credentials(const User &user, const Credentials &creds) override {
        auto pw_it = creds.find("password");
        if (pw_it == creds.end()) return false;
        return Hash::check(pw_it->second, user.auth_password());
    }

private:
    std::unordered_map<std::string, User> users_;
};

} // namespace caramel::auth
