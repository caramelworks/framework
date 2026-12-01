#pragma once
#include <concepts>
#include <functional>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <typeinfo>
#include <utility>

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
    template <class T> std::shared_ptr<T> make() {
        ErasedFactory fallback;
        if constexpr (std::default_initializable<T>)
            fallback = [](Container &) { return std::make_shared<T>(); };
        return std::static_pointer_cast<T>(resolve(typeid(T), std::move(fallback)));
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
    template <class T, class Factory> void register_factory(Factory factory, Lifetime lifetime) {
        static_assert(std::is_invocable_r_v<std::shared_ptr<T>, Factory &, Container &>,
                      "A service factory must return shared_ptr<T> and accept Container&");
        register_binding(
            typeid(T),
            [factory = std::move(factory)](Container &container) mutable {
                // Convert to the contract before erasing, including base offsets.
                std::shared_ptr<T> value = std::invoke(factory, container);
                return std::shared_ptr<void>(std::move(value));
            },
            lifetime);
    }
    void register_binding(const std::type_info &type, ErasedFactory factory, Lifetime lifetime);
    void register_instance(const std::type_info &type, std::shared_ptr<void> value);
    bool contains(const std::type_info &type) const;
    std::shared_ptr<void> resolve(const std::type_info &type, ErasedFactory fallback);
    struct Impl;
    explicit Container(std::unique_ptr<Impl> implementation);
    std::unique_ptr<Impl> impl_;
};
} // namespace caramel
