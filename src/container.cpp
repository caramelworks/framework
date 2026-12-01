#include <algorithm>
#include <caramel/container.hpp>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <typeindex>
#include <vector>
#ifdef __GNUG__
#include <cxxabi.h>
#endif

namespace caramel {
namespace {
std::string type_name(const std::type_info &type) {
#ifdef __GNUG__
    int status = 0;
    std::unique_ptr<char, decltype(&std::free)> name(
        abi::__cxa_demangle(type.name(), nullptr, nullptr, &status), &std::free);
    if (status == 0 && name)
        return name.get();
#endif
    return type.name();
}
} // namespace
struct Container::Impl {
    struct Binding {
        ErasedFactory factory;
        Lifetime lifetime;
        std::shared_ptr<void> instance;
    };
    struct Frame {
        std::type_index type;
        std::string name;
        Lifetime lifetime;
    };
    struct Registry {
        // Serialize construction and publication, not service use or HTTP handlers.
        std::recursive_mutex mutex;
        std::map<std::type_index, Binding> bindings;
        std::vector<Frame> stack;
        bool frozen = false;
    };
    std::shared_ptr<Registry> registry;
    bool is_scope = false;
    std::map<std::type_index, std::shared_ptr<void>> instances;
    Impl() : registry(std::make_shared<Registry>()) {}
    explicit Impl(std::shared_ptr<Registry> shared) : registry(std::move(shared)), is_scope(true) {}
};
Container::Container() : impl_(std::make_unique<Impl>()) {}
Container::Container(std::unique_ptr<Impl> implementation) : impl_(std::move(implementation)) {}
Container::~Container() = default;
void Container::register_binding(const std::type_info &type, ErasedFactory factory,
                                 Lifetime lifetime) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    if (!registry.stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    if (registry.frozen)
        throw ContainerError(
            "Container bindings are frozen; register services before creating scopes");
    registry.bindings.insert_or_assign(std::type_index(type),
                                       Impl::Binding{std::move(factory), lifetime, {}});
}
void Container::register_instance(const std::type_info &type, std::shared_ptr<void> value) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    if (!impl_->is_scope) {
        register_binding(
            type, [value = std::move(value)](Container &) { return value; }, Lifetime::Singleton);
        return;
    }
    if (!registry.stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    const auto found = registry.bindings.find(type);
    if (found == registry.bindings.end() || found->second.lifetime != Lifetime::Scoped)
        throw ContainerError("Scope instances require a scoped binding: " + type_name(type));
    impl_->instances.insert_or_assign(type, std::move(value));
}
void Container::freeze() {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    if (!registry.stack.empty())
        throw ContainerError("Cannot freeze or create a scope during resolution");
    registry.frozen = true;
}
Container Container::scope() {
    freeze();
    return Container(std::make_unique<Impl>(impl_->registry));
}
bool Container::contains(const std::type_info &type) const {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    return registry.bindings.contains(type);
}
std::shared_ptr<void> Container::resolve(const std::type_info &type, ErasedFactory fallback) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    const std::type_index key(type);
    const auto found = registry.bindings.find(key);
    auto *binding = found == registry.bindings.end() ? nullptr : &found->second;
    const auto lifetime = binding ? binding->lifetime : Lifetime::Transient;
    if (lifetime == Lifetime::Scoped) {
        if (!impl_->is_scope)
            throw ContainerError("Scoped service requires an active scope: " + type_name(type));
        if (std::ranges::any_of(registry.stack, [](const auto &frame) {
                return frame.lifetime == Lifetime::Singleton;
            }))
            throw ContainerError("Singleton cannot depend on scoped service: " + type_name(type));
        if (auto cached = impl_->instances.find(key); cached != impl_->instances.end())
            return cached->second;
    }
    if (binding && binding->instance)
        return binding->instance;
    if (std::ranges::any_of(registry.stack, [&](const auto &frame) { return frame.type == key; })) {
        std::string path;
        for (const auto &frame : registry.stack)
            path += frame.name + " -> ";
        throw ContainerError("Circular dependency: " + path + type_name(type));
    }
    if (!binding && !fallback)
        throw ContainerError("Cannot resolve " + type_name(type) +
                             "; register a bind<T> factory for its constructor dependencies");
    registry.stack.push_back({key, type_name(type), lifetime});
    struct Pop {
        std::vector<Impl::Frame> &stack;
        ~Pop() { stack.pop_back(); }
    } pop{registry.stack};
    auto value = binding ? binding->factory(*this) : fallback(*this);
    if (!value)
        throw ContainerError("Factory returned null for " + type_name(type));
    if (lifetime == Lifetime::Singleton)
        binding->instance = value;
    else if (lifetime == Lifetime::Scoped)
        impl_->instances.emplace(key, value);
    return value;
}
} // namespace caramel
