#pragma once
#include <functional>
#include <stdexcept>
#include <string>
#include <unordered_map>
namespace caramel {

// CRTP mixin that provides a Laravel-like macro registry for a class.
//
// Because C++ has no runtime reflection, macros are stored as callables
// keyed by name and invoked explicitly through call().  This documents the
// intentional difference from PHP's __call() magic.
//
// Usage:
//   class Builder : public Macroable<Builder> { ... };
//   Builder::macro("reset", [](Builder &b){ b.clear(); });
//   if (Builder::has_macro("reset")) b.call("reset");
//
// Macros are per-class (stored in a function-local static map).
template <class Derived>
class Macroable {
  public:
    using MacroFn = std::function<void(Derived &)>;

    // Register a named macro.  Registering twice overwrites.
    static void macro(const std::string &name, MacroFn fn) {
        registry_()[name] = std::move(fn);
    }

    // Returns true if a macro with this name has been registered.
    static bool has_macro(const std::string &name) {
        return registry_().count(name) > 0;
    }

    // Removes a macro from the registry.
    static void flush_macros() { registry_().clear(); }

    // Invoke the named macro, passing *this as the first argument.
    // Throws std::runtime_error if the macro does not exist.
    void call(const std::string &name) {
        auto &reg = registry_();
        auto it = reg.find(name);
        if (it == reg.end())
            throw std::runtime_error("Macro not found: " + name);
        it->second(static_cast<Derived &>(*this));
    }

  private:
    static std::unordered_map<std::string, MacroFn> &registry_() {
        static std::unordered_map<std::string, MacroFn> s;
        return s;
    }
};

} // namespace caramel
