#pragma once
#include <concepts>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

namespace caramel {
class ContainerError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Owns service bindings. Factories receive this resolver explicitly; no global container.
class Container {
  public:
    Container();
    ~Container();
    Container(const Container &) = delete;
    Container &operator=(const Container &) = delete;

    template <class Consumer, class Dependency> struct Needs {
        Container &container;
        template <class Factory> void give(Factory factory) {
            container.register_contextual(typeid(Consumer), typeid(Dependency),
                                          erase<Dependency>(std::move(factory)));
        }
        template <class Concrete> void give() {
            give([](Container &resolver) { return resolver.make<Concrete>(); });
        }
    };
    template <class Consumer> struct When {
        Container &container;
        template <class Dependency> Needs<Consumer, Dependency> needs() { return {container}; }
    };
    template <class Consumer> When<Consumer> when() { return {*this}; }
    template <class T, class... Dependencies> static auto inject() {
        static_assert(std::constructible_from<T, std::shared_ptr<Dependencies>...>,
                      "Constructor must accept shared_ptr dependencies in the declared order");
        return [](Container &container) {
            // Braced tuple construction guarantees dependency resolution left to right.
            auto values = std::tuple{container.make<Dependencies>()...};
            return std::apply(
                [](auto... dependencies) {
                    return std::make_shared<T>(std::move(dependencies)...);
                },
                std::move(values));
        };
    }

    template <class T, class Factory> void bind(Factory factory) {
        register_factory<T>(std::move(factory), Lifetime::Transient);
    }
    template <class T, class Concrete = T> void bind() { bind<T>(construction<T, Concrete>()); }
    template <class T, class Factory> void singleton(Factory factory) {
        register_factory<T>(std::move(factory), Lifetime::Singleton);
    }
    template <class T, class Concrete = T> void singleton() {
        singleton<T>(construction<T, Concrete>());
    }
    template <class T, class Factory> void scoped(Factory factory) {
        register_factory<T>(std::move(factory), Lifetime::Scoped);
    }
    template <class T, class Concrete = T> void scoped() { scoped<T>(construction<T, Concrete>()); }
    // Freeze shared registrations and create an independent, explicitly owned scope.
    Container scope();
    void freeze();
    template <class T> void instance(std::shared_ptr<T> value) {
        if (!value)
            throw ContainerError("Cannot register a null instance");
        register_instance(typeid(T), std::move(value));
    }
    template <class T> bool bound() const { return contains(typeid(T)); }
    std::vector<std::string> binding_names() const { return binding_names_impl(); }
    bool bound_name(const std::string &name) const { return bound_name_impl(name); }
    template <class T> std::shared_ptr<T> make() {
        ErasedFactory fallback;
        if constexpr (std::default_initializable<T>)
            fallback = [](Container &) { return std::make_shared<T>(); };
        return std::static_pointer_cast<T>(resolve(typeid(T), std::move(fallback)));
    }

    // Alias: resolving Abstract delegates to Concrete.
    template <class Abstract, class Concrete> void alias() {
        static_assert(std::convertible_to<std::shared_ptr<Concrete>, std::shared_ptr<Abstract>>,
                      "Concrete must implement Abstract");
        register_alias(typeid(Abstract), typeid(Concrete));
    }

    // Tags: group service types under a string label; tagged() resolves all of them.
    template <class... Services> void tag(std::string label) {
        register_tag(std::move(label), {&typeid(Services)...});
    }
    // Returns resolved instances for all services tagged with the given label.
    std::vector<std::shared_ptr<void>> tagged(const std::string &label);

    // Resolving callback: called after each instance of T is constructed.
    template <class T, class Callback>
        requires std::invocable<Callback &, T &, Container &>
    void resolving(Callback callback) {
        register_resolving(&typeid(T), [cb = std::move(callback)](std::shared_ptr<void> &value,
                                                                  Container &container) mutable {
            cb(*std::static_pointer_cast<T>(value), container);
        });
    }
    // Global resolving callback: called after any instance is constructed.
    template <class Callback>
        requires std::invocable<Callback &, std::shared_ptr<void> &, Container &>
    void resolving(Callback callback) {
        register_resolving({}, [cb = std::move(callback)](std::shared_ptr<void> &value,
                                                          Container &container) mutable {
            cb(value, container);
        });
    }

    // Rebinding callback: called when an already-registered abstract is rebound.
    template <class T, class Callback>
        requires std::invocable<Callback &, std::shared_ptr<T>, Container &>
    void rebinding(Callback callback) {
        register_rebinding(typeid(T), [cb = std::move(callback)](std::shared_ptr<void> value,
                                                                  Container &container) mutable {
            cb(std::static_pointer_cast<T>(value), container);
        });
    }

  private:
    enum class Lifetime { Transient, Singleton, Scoped };
    using ErasedFactory = std::function<std::shared_ptr<void>(Container &)>;
    template <class T, class Concrete> static auto construction() {
        static_assert(std::convertible_to<std::shared_ptr<Concrete>, std::shared_ptr<T>>,
                      "Concrete must implement the requested contract");
        return [](Container &container) -> std::shared_ptr<T> {
            if constexpr (std::same_as<T, Concrete>) {
                static_assert(std::default_initializable<T>,
                              "Supply a factory for a service with constructor dependencies");
                return std::make_shared<T>();
            } else {
                return container.make<Concrete>();
            }
        };
    }
    template <class T, class Factory> static ErasedFactory erase(Factory factory) {
        static_assert(std::is_invocable_r_v<std::shared_ptr<T>, Factory &, Container &>,
                      "A service factory must return shared_ptr<T> and accept Container&");
        return [factory = std::move(factory)](Container &container) mutable {
            // Convert to the contract before erasing, including base offsets.
            std::shared_ptr<T> value = std::invoke(factory, container);
            return std::shared_ptr<void>(std::move(value));
        };
    }
    template <class T, class Factory> void register_factory(Factory factory, Lifetime lifetime) {
        register_binding(typeid(T), erase<T>(std::move(factory)), lifetime);
    }
    using ResolvingCallback =
        std::function<void(std::shared_ptr<void> &value, Container &container)>;
    void register_contextual(const std::type_info &consumer, const std::type_info &dependency,
                             ErasedFactory factory);
    void register_binding(const std::type_info &type, ErasedFactory factory, Lifetime lifetime);
    void register_instance(const std::type_info &type, std::shared_ptr<void> value);
    void register_alias(const std::type_info &abstract, const std::type_info &concrete);
    void register_tag(std::string label, std::vector<const std::type_info *> types);
    void register_resolving(const std::type_info *type, ResolvingCallback callback);
    void register_rebinding(const std::type_info &type, ResolvingCallback callback);
    bool contains(const std::type_info &type) const;
    std::vector<std::string> binding_names_impl() const;
    bool bound_name_impl(const std::string &name) const;
    std::shared_ptr<void> resolve(const std::type_info &type, ErasedFactory fallback);
    struct Impl;
    explicit Container(std::unique_ptr<Impl> implementation);
    std::unique_ptr<Impl> impl_;
};
} // namespace caramel
