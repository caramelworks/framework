#pragma once
#include <any>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace caramel::auth {

// Thrown by Gate::authorize() when an ability check fails.
class AuthorizationException : public std::runtime_error {
  public:
    using runtime_error::runtime_error;
    explicit AuthorizationException(std::string_view ability)
        : runtime_error("This action is unauthorized: " + std::string(ability)) {}
};

// Gate<User> — type-safe authorization gate keyed on a user type.
//
// Usage:
//   caramel::auth::Gate<AppUser> gate;
//   gate.define<Post>("edit", [](const AppUser& u, const Post& p) {
//       return u.id == p.user_id;
//   });
//   gate.allows("edit", user, post);    // true/false
//   gate.authorize("edit", user, post); // throws AuthorizationException if denied
//
// Before hooks run first; returning a bool short-circuits the ability check.
// After hooks can override the final result.
//
// Policies group related abilities and self-register:
//   struct PostPolicy {
//       void register_abilities(Gate<AppUser>& g) {
//           g.define<Post>("view",   [](const AppUser&, const Post&) { return true; });
//           g.define<Post>("update", [](const AppUser& u, const Post& p) { return u.id == p.user_id; });
//       }
//   };
//   gate.policy<PostPolicy>();
template <typename User>
class Gate {
  public:
    using AbilityFn = std::function<bool(const User &, std::any)>;
    using BeforeFn  = std::function<std::optional<bool>(const User &, std::string_view)>;
    using AfterFn   = std::function<std::optional<bool>(const User &, std::string_view, bool)>;

    // ---- Ability registration ----------------------------------------------

    // Register a no-model ability.
    Gate &define(std::string name, std::function<bool(const User &)> fn) {
        abilities_[std::move(name)] = [fn = std::move(fn)](const User &u, std::any) {
            return fn(u);
        };
        return *this;
    }

    // Register a typed-model ability (model is copied into std::any on check).
    template <typename M>
    Gate &define(std::string name, std::function<bool(const User &, const M &)> fn) {
        abilities_[std::move(name)] = [fn = std::move(fn)](const User &u, std::any m) {
            return fn(u, std::any_cast<const M &>(m));
        };
        return *this;
    }

    // Register a raw any-model ability (advanced / internal use).
    Gate &define(std::string name, AbilityFn fn) {
        abilities_[std::move(name)] = std::move(fn);
        return *this;
    }

    // ---- Hooks -------------------------------------------------------------

    // Add a before hook. Return a bool to short-circuit the ability check.
    // Return std::nullopt to continue to the ability or the next hook.
    Gate &before(BeforeFn fn) {
        before_.push_back(std::move(fn));
        return *this;
    }

    // Add an after hook. Return a bool to override the final result.
    // Return std::nullopt to leave the result unchanged.
    Gate &after(AfterFn fn) {
        after_.push_back(std::move(fn));
        return *this;
    }

    // ---- No-model checks ---------------------------------------------------

    bool allows(std::string_view ability, const User &user) const {
        return check(ability, user, {});
    }
    bool denies(std::string_view ability, const User &user) const {
        return !allows(ability, user);
    }
    void authorize(std::string_view ability, const User &user) const {
        if (!allows(ability, user))
            throw AuthorizationException(ability);
    }

    // ---- Typed-model checks ------------------------------------------------

    template <typename M>
    bool allows(std::string_view ability, const User &user, const M &model) const {
        return check(ability, user, std::any(model));
    }
    template <typename M>
    bool denies(std::string_view ability, const User &user, const M &model) const {
        return !allows(ability, user, model);
    }
    template <typename M>
    void authorize(std::string_view ability, const User &user, const M &model) const {
        if (!allows(ability, user, model))
            throw AuthorizationException(ability);
    }

    // ---- Inspection --------------------------------------------------------

    bool has(std::string_view ability) const {
        return abilities_.contains(std::string(ability));
    }

    std::vector<std::string> abilities() const {
        std::vector<std::string> names;
        names.reserve(abilities_.size());
        for (const auto &[name, _] : abilities_)
            names.push_back(name);
        return names;
    }

    // ---- Policy registration -----------------------------------------------

    // Instantiate policy P and call its register_abilities(*this).
    // P must have: void register_abilities(Gate<User>&)
    template <typename P, typename... Args>
    Gate &policy(Args &&...args) {
        P p(std::forward<Args>(args)...);
        p.register_abilities(*this);
        return *this;
    }

  private:
    bool check(std::string_view ability, const User &user, std::any model) const {
        // Before hooks: short-circuit if any returns a value
        for (const auto &fn : before_) {
            if (auto r = fn(user, ability); r.has_value())
                return *r;
        }
        // Ability lookup: undefined ability → false
        bool result = false;
        auto it = abilities_.find(std::string(ability));
        if (it != abilities_.end())
            result = it->second(user, model);
        // After hooks: may override result
        for (const auto &fn : after_) {
            if (auto r = fn(user, ability, result); r.has_value())
                result = *r;
        }
        return result;
    }

    std::unordered_map<std::string, AbilityFn> abilities_;
    std::vector<BeforeFn> before_;
    std::vector<AfterFn> after_;
};

} // namespace caramel::auth
