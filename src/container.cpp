#include <algorithm>
#include <caramel/container.hpp>
#include <cstdlib>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <typeindex>
#include <vector>
#ifdef __GNUG__
#include <cxxabi.h>
#endif

namespace caramel {
namespace {
std::string type_name(const char *mangled) {
#ifdef __GNUG__
    int status = 0;
    std::unique_ptr<char, decltype(&std::free)> name(
        abi::__cxa_demangle(mangled, nullptr, nullptr, &status), &std::free);
    if (status == 0 && name)
        return name.get();
#endif
    return mangled;
}
std::string type_name(const std::type_info &type) { return type_name(type.name()); }
std::string type_name(const std::type_index &type) { return type_name(type.name()); }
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
        const ErasedFactory *context;
    };
    struct ResolvingEntry {
        std::optional<std::type_index> type; // empty = global
        ResolvingCallback callback;
    };
    struct Registry {
        // Serialize construction and publication, not service use or HTTP handlers.
        std::recursive_mutex mutex;
        std::map<std::type_index, Binding> bindings;
        std::map<std::pair<std::type_index, std::type_index>, ErasedFactory> contextual;
        std::map<std::type_index, std::type_index> aliases;
        std::map<std::string, std::vector<const std::type_info *>> tags;
        std::vector<ResolvingEntry> resolving_callbacks;
        std::map<std::type_index, std::vector<ResolvingCallback>> rebinding_callbacks;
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
    std::unique_lock lock(registry.mutex);
    if (!registry.stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    if (registry.frozen)
        throw ContainerError(
            "Container bindings are frozen; register services before creating scopes");
    const std::type_index key(type);
    const bool was_bound = registry.bindings.contains(key);
    registry.bindings.insert_or_assign(key, Impl::Binding{std::move(factory), lifetime, {}});
    // Collect rebinding callbacks, then release the lock so callbacks may call make<>.
    std::vector<ResolvingCallback> notify;
    if (was_bound) {
        const auto it = registry.rebinding_callbacks.find(key);
        if (it != registry.rebinding_callbacks.end())
            notify = it->second;
    }
    lock.unlock();
    for (auto &cb : notify) {
        std::shared_ptr<void> resolved = resolve(type, {});
        cb(resolved, *this);
    }
}
void Container::register_contextual(const std::type_info &consumer,
                                    const std::type_info &dependency, ErasedFactory factory) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    if (!registry.stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    if (registry.frozen)
        throw ContainerError(
            "Container bindings are frozen; register contextual services before scopes");
    registry.contextual.insert_or_assign(
        std::make_pair(std::type_index(consumer), std::type_index(dependency)), std::move(factory));
}
void Container::register_alias(const std::type_info &abstract, const std::type_info &concrete) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    if (!registry.stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    if (registry.frozen)
        throw ContainerError("Container bindings are frozen; register aliases before creating scopes");
    if (std::type_index(abstract) == std::type_index(concrete))
        throw ContainerError("An alias cannot point to itself: " + type_name(abstract));
    registry.aliases.insert_or_assign(std::type_index(abstract), std::type_index(concrete));
}
void Container::register_tag(std::string label, std::vector<const std::type_info *> types) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    if (!registry.stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    if (registry.frozen)
        throw ContainerError("Container bindings are frozen; register tags before creating scopes");
    auto &entry = registry.tags[std::move(label)];
    for (const auto *t : types)
        entry.push_back(t);
}
void Container::register_resolving(const std::type_info *type, ResolvingCallback callback) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    std::optional<std::type_index> key;
    if (type)
        key = std::type_index(*type);
    registry.resolving_callbacks.push_back({std::move(key), std::move(callback)});
}
void Container::register_rebinding(const std::type_info &type, ResolvingCallback callback) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    registry.rebinding_callbacks[std::type_index(type)].push_back(std::move(callback));
}
std::vector<std::shared_ptr<void>> Container::tagged(const std::string &label) {
    auto &registry = *impl_->registry;
    std::vector<const std::type_info *> keys;
    {
        std::lock_guard lock(registry.mutex);
        const auto it = registry.tags.find(label);
        if (it == registry.tags.end())
            return {};
        keys = it->second;
    }
    std::vector<std::shared_ptr<void>> result;
    result.reserve(keys.size());
    for (const auto *t : keys)
        result.push_back(resolve(*t, {}));
    return result;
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
std::vector<std::string> Container::binding_names_impl() const {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    std::vector<std::string> names;
    names.reserve(registry.bindings.size());
    for (const auto &[key, _] : registry.bindings)
        names.push_back(type_name(key));
    std::sort(names.begin(), names.end());
    return names;
}
bool Container::bound_name_impl(const std::string &name) const {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    for (const auto &[key, _] : registry.bindings)
        if (type_name(key) == name)
            return true;
    return false;
}
std::shared_ptr<void> Container::resolve(const std::type_info &type, ErasedFactory fallback) {
    auto &registry = *impl_->registry;
    std::lock_guard lock(registry.mutex);
    // Alias resolution: redirect to concrete type if an alias is registered.
    std::type_index key(type);
    {
        auto cursor = registry.aliases.find(key);
        while (cursor != registry.aliases.end()) {
            key = cursor->second;
            cursor = registry.aliases.find(key);
        }
    }
    const auto found = registry.bindings.find(key);
    auto *binding = found == registry.bindings.end() ? nullptr : &found->second;
    ErasedFactory *context = nullptr;
    if (!registry.stack.empty()) {
        auto match = registry.contextual.find({registry.stack.back().type, key});
        if (match != registry.contextual.end())
            context = &match->second;
    }
    const auto declared_lifetime = binding ? binding->lifetime : Lifetime::Transient;
    const auto lifetime = context ? Lifetime::Transient : declared_lifetime;
    // Contextual replacements bypass caches, but cannot weaken a declared scoped boundary.
    if (declared_lifetime == Lifetime::Scoped) {
        if (!impl_->is_scope)
            throw ContainerError("Scoped service requires an active scope: " + type_name(type));
        if (std::ranges::any_of(registry.stack, [](const auto &frame) {
                return frame.lifetime == Lifetime::Singleton;
            }))
            throw ContainerError("Singleton cannot depend on scoped service: " + type_name(type));
        if (!context) {
            if (auto cached = impl_->instances.find(key); cached != impl_->instances.end())
                return cached->second;
        }
    }
    if (!context && binding && binding->instance)
        return binding->instance;
    if (std::ranges::any_of(registry.stack, [&](const auto &frame) {
            return frame.type == key && frame.context == context;
        })) {
        std::string path;
        for (const auto &frame : registry.stack)
            path += frame.name + " -> ";
        throw ContainerError("Circular dependency: " + path + type_name(type));
    }
    if (!context && !binding && !fallback)
        throw ContainerError("Cannot resolve " + type_name(type) +
                             "; register a bind<T> factory for its constructor dependencies");
    registry.stack.push_back({key, type_name(type), lifetime, context});
    struct Pop {
        std::vector<Impl::Frame> &stack;
        ~Pop() { stack.pop_back(); }
    } pop{registry.stack};
    auto value = context ? (*context)(*this) : binding ? binding->factory(*this) : fallback(*this);
    if (!value)
        throw ContainerError("Factory returned null for " + type_name(key));
    if (lifetime == Lifetime::Singleton)
        binding->instance = value;
    else if (lifetime == Lifetime::Scoped)
        impl_->instances.emplace(key, value);
    // Fire resolving callbacks (type-specific, then global).
    for (auto &entry : registry.resolving_callbacks) {
        if (!entry.type || *entry.type == key)
            entry.callback(value, *this);
    }
    return value;
}
} // namespace caramel
