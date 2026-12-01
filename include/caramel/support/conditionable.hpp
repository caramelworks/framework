#pragma once
#include <utility>
namespace caramel {

// CRTP mixin providing fluent conditional operators.
//
// Usage:
//   class Builder : public Conditionable<Builder> { ... };
//   builder.when(flag, [](Builder &b){ b.set_foo(); });
//   builder.unless(flag, [](Builder &b){ b.set_bar(); });
//
// when() calls fn(derived) if condition is true; unless() is the inverse.
// Both return Derived& for method chaining.
template <class Derived>
class Conditionable {
  public:
    template <class Fn>
    Derived &when(bool condition, Fn fn) {
        if (condition) fn(static_cast<Derived &>(*this));
        return static_cast<Derived &>(*this);
    }

    template <class Fn>
    Derived &unless(bool condition, Fn fn) {
        return when(!condition, std::move(fn));
    }

    // Const overloads — fn receives a const ref.  Return *this for chaining.
    template <class Fn>
    const Derived &when(bool condition, Fn fn) const {
        if (condition) fn(static_cast<const Derived &>(*this));
        return static_cast<const Derived &>(*this);
    }

    template <class Fn>
    const Derived &unless(bool condition, Fn fn) const {
        return when(!condition, std::move(fn));
    }
};

} // namespace caramel
