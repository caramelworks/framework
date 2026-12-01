#pragma once
// caramel/auth/guard.hpp — session-backed authentication guard

#include "user_provider.hpp"
#include <caramel/session/session.hpp>

#include <optional>
#include <string>

namespace caramel::auth {

// ---------------------------------------------------------------------------
// SessionGuard<User> — authenticate users via a Session-backed store
//
// Laravel equivalent: Auth::guard('web') with session driver
//
// Usage:
//   SessionGuard<AppUser> guard(session, provider);
//   if (guard.attempt({{"email","a@b.com"},{"password","secret"}})) { ... }
//   auto user = guard.user();
//   guard.logout();
// ---------------------------------------------------------------------------
template<typename User>
class SessionGuard {
public:
    using Credentials = std::unordered_map<std::string, std::string>;

    SessionGuard(Session &session, UserProvider<User> &provider)
        : session_(session), provider_(provider) {}

    // ---- check / user retrieval -------------------------------------------

    // Returns the currently authenticated user, loading from session if needed.
    std::optional<User> user() {
        if (user_) return user_;                     // already resolved this request
        auto id_opt = session_.get(session_key_);
        if (!id_opt) return std::nullopt;
        user_ = provider_.retrieve_by_id(*id_opt);
        return user_;
    }

    // Returns true if a user is authenticated.
    bool check() { return user().has_value(); }

    // Returns the authenticated user's ID string, or nullopt.
    std::optional<std::string> id() {
        if (auto u = user()) return u->auth_id();
        return std::nullopt;
    }

    // ---- attempt / login / logout -----------------------------------------

    // Attempt to authenticate with credentials; returns true on success.
    bool attempt(const Credentials &credentials, bool remember = false) {
        auto candidate = provider_.retrieve_by_credentials(credentials);
        if (!candidate) return false;
        if (!provider_.validate_credentials(*candidate, credentials)) return false;
        login(*candidate, remember);
        return true;
    }

    // Log in an already-validated user.
    void login(const User &user, bool /*remember*/ = false) {
        session_.put(session_key_, user.auth_id());
        session_.regenerate(/*destroy_old=*/true);  // session fixation protection
        user_ = user;
    }

    // Log out the current user.
    void logout() {
        session_.forget(session_key_);
        session_.regenerate(/*destroy_old=*/true);
        user_.reset();
    }

    // ---- once — authenticate for current request only (no session write) --
    bool once(const Credentials &credentials) {
        auto candidate = provider_.retrieve_by_credentials(credentials);
        if (!candidate) return false;
        if (!provider_.validate_credentials(*candidate, credentials)) return false;
        user_ = *candidate;
        return true;
    }

    // ---- guest ------------------------------------------------------------
    bool guest() { return !check(); }

    // ---- configuration ----------------------------------------------------
    void set_session_key(std::string key) { session_key_ = std::move(key); }
    const std::string &session_key() const { return session_key_; }

private:
    Session &session_;
    UserProvider<User> &provider_;
    std::optional<User> user_;
    std::string session_key_ = "auth_id";
};

} // namespace caramel::auth
