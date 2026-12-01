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
        bool shared;
        std::shared_ptr<void> instance;
    };
    struct Frame {
        std::type_index type;
        std::string name;
    };
    // Serializes construction, not service use. Recursive factories stay on the same thread.
    std::recursive_mutex mutex;
    std::map<std::type_index, Binding> bindings;
    std::vector<Frame> stack;
};
Container::Container() : impl_(std::make_unique<Impl>()) {}
Container::~Container() = default;
void Container::register_binding(const std::type_info &type, ErasedFactory factory, bool shared) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->stack.empty())
        throw ContainerError("Container registration during resolution is not supported");
    impl_->bindings.insert_or_assign(std::type_index(type),
                                     Impl::Binding{std::move(factory), shared, {}});
}
bool Container::contains(const std::type_info &type) const {
    std::lock_guard lock(impl_->mutex);
    return impl_->bindings.contains(type);
}
std::shared_ptr<void> Container::resolve(const std::type_info &type, ErasedFactory fallback) {
    std::lock_guard lock(impl_->mutex);
    const std::type_index key(type);
    const auto found = impl_->bindings.find(key);
    auto *binding = found == impl_->bindings.end() ? nullptr : &found->second;
    if (binding && binding->instance)
        return binding->instance;
    if (std::ranges::any_of(impl_->stack, [&](const auto &frame) { return frame.type == key; })) {
        std::string path;
        for (const auto &frame : impl_->stack)
            path += frame.name + " -> ";
        throw ContainerError("Circular dependency: " + path + type_name(type));
    }
    if (!binding && !fallback)
        throw ContainerError("Cannot resolve " + type_name(type) +
                             "; register a bind<T> factory for its constructor dependencies");
    impl_->stack.push_back({key, type_name(type)});
    struct Pop {
        std::vector<Impl::Frame> &stack;
        ~Pop() { stack.pop_back(); }
    } pop{impl_->stack};
    auto value = binding ? binding->factory(*this) : fallback(*this);
    if (!value)
        throw ContainerError("Factory returned null for " + type_name(type));
    if (binding && binding->shared)
        binding->instance = value;
    return value;
}
} // namespace caramel
