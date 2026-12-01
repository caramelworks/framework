#include <atomic>
#include <caramel/container.hpp>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const std::string &message) {
    try {
        action();
    } catch (const caramel::ContainerError &error) {
        require(std::string(error.what()).find(message) != std::string::npos, error.what());
        return;
    }
    throw std::runtime_error("Expected ContainerError: " + message);
}
struct Store {
    virtual ~Store() = default;
    virtual std::string name() const = 0;
};
struct Prefix {
    virtual ~Prefix() = default;
    int padding = 17;
};
// Non-first base tests pointer adjustment before erasing shared_ptr to void.
struct MemoryStore : Prefix, Store {
    std::string name() const override { return "memory"; }
};
struct Service {
    std::shared_ptr<Store> store;
    explicit Service(std::shared_ptr<Store> value) : store(std::move(value)) {}
};
struct A {};
struct B {};
} // namespace
int main() {
    try {
        caramel::Container container;
        require(!container.bound<MemoryStore>(), "Unregistered type reported bound");
        require(container.make<MemoryStore>() != container.make<MemoryStore>(),
                "Default construction should be transient");
        container.bind<Store, MemoryStore>();
        require(container.bound<Store>(), "Binding absent");
        require(container.make<Store>()->name() == "memory", "Interface pointer adjustment");
        require(container.make<Store>() != container.make<Store>(), "Transient was cached");
        container.singleton<MemoryStore>();
        auto first = container.make<MemoryStore>();
        require(first == container.make<MemoryStore>(), "Singleton identity changed");
        require(container.make<Store>() == first, "Interface should resolve concrete binding");
        container.bind<Service>(
            [](auto &c) { return std::make_shared<Service>(c.template make<Store>()); });
        require(container.make<Service>()->store == first, "Factory dependency resolution");
        auto instance = std::make_shared<std::string>("configuration");
        container.instance(instance);
        require(container.make<std::string>() == instance, "Supplied instance identity");
        container.singleton<MemoryStore>([](auto &) { return std::make_shared<MemoryStore>(); });
        require(container.make<MemoryStore>() != first, "Rebinding retained stale singleton");
        require(first->name() == "memory", "Rebinding invalidated existing owners");

        caramel::Container missing;
        rejects([&] { missing.make<Store>(); }, "Store");
        rejects([&] { missing.make<Service>(); }, "bind");
        rejects([&] { missing.instance<Store>(nullptr); }, "null");
        missing.bind<A>([](auto &) { return std::shared_ptr<A>{}; });
        rejects([&] { missing.make<A>(); }, "null");
        missing.bind<A>([](auto &c) { return c.template make<A>(); });
        rejects([&] { missing.make<A>(); }, "Circular dependency");
        missing.bind<A>([](auto &c) {
            c.template make<B>();
            return std::make_shared<A>();
        });
        missing.bind<B>([](auto &c) {
            c.template make<A>();
            return std::make_shared<B>();
        });
        rejects([&] { missing.make<A>(); }, " -> ");
        missing.bind<B>();
        require(bool(missing.make<A>()), "Cycle exception poisoned resolution stack");

        int attempts = 0;
        missing.singleton<A>([&](auto &) {
            if (++attempts == 1)
                throw std::runtime_error("expected factory failure");
            return std::make_shared<A>();
        });
        try {
            missing.make<A>();
            throw std::logic_error("Factory did not throw");
        } catch (const std::runtime_error &error) {
            require(std::string(error.what()) == "expected factory failure", error.what());
        }
        require(bool(missing.make<A>()) && attempts == 2, "Failed singleton not retried");
        require(bool(missing.make<A>()) && attempts == 2, "Successful singleton not cached");
        missing.bind<A>([](auto &c) {
            c.template bind<B>();
            return std::make_shared<A>();
        });
        rejects([&] { missing.make<A>(); }, "registration during resolution");
        missing.bind<A>();
        require(bool(missing.make<A>()), "Registration failure poisoned stack");

        caramel::Container shared;
        std::atomic<int> constructions{0};
        shared.singleton<A>([&](auto &) {
            ++constructions;
            return std::make_shared<A>();
        });
        std::vector<std::future<std::shared_ptr<A>>> results;
        for (int i = 0; i < 16; ++i)
            results.push_back(std::async(std::launch::async, [&] { return shared.make<A>(); }));
        auto expected = shared.make<A>();
        for (auto &result : results)
            require(result.get() == expected, "Concurrent singleton identity changed");
        require(constructions == 1, "Concurrent duplicate singleton construction");
        std::weak_ptr<A> released;
        {
            caramel::Container owned;
            owned.singleton<A>();
            released = owned.make<A>();
        }
        require(released.expired(), "Container failed to release singleton");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
