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
struct State {
    int count = 0;
};
struct Shared {};
struct Indirect {
    std::shared_ptr<State> state;
};
struct Captive {
    std::shared_ptr<Indirect> indirect;
};
struct Direct {
    std::shared_ptr<State> state;
};
} // namespace
int main() {
    try {
        caramel::Container root;
        root.scoped<State>();
        root.singleton<Shared>();
        root.bind<Indirect>(
            [](auto &c) { return std::make_shared<Indirect>(c.template make<State>()); });
        root.singleton<Captive>(
            [](auto &c) { return std::make_shared<Captive>(c.template make<Indirect>()); });
        root.singleton<Direct>(
            [](auto &c) { return std::make_shared<Direct>(c.template make<State>()); });
        rejects([&] { root.make<State>(); }, "active scope");
        auto first = root.scope();
        auto second = root.scope();
        auto state = first.make<State>();
        ++state->count;
        require(first.make<State>() == state, "Scope did not cache its instance");
        require(second.make<State>() != state && second.make<State>()->count == 0,
                "Scopes leaked state");
        require(first.make<Shared>() == second.make<Shared>() &&
                    first.make<Shared>() == root.make<Shared>(),
                "Singleton not shared across scopes");
        rejects([&] { root.bind<Shared>(); }, "frozen");
        rejects([&] { first.bind<Shared>(); }, "frozen");
        rejects([&] { first.make<Direct>(); }, "Singleton cannot depend");
        rejects([&] { first.make<Captive>(); }, "Singleton cannot depend");
        require(first.make<Indirect>()->state == state, "Failed captive poisoned scope");
        rejects([&] { first.instance(std::make_shared<Shared>()); }, "scoped binding");
        auto seeded = std::make_shared<State>();
        seeded->count = 7;
        second.instance(seeded);
        require(second.make<State>() == seeded, "Scope instance was not seeded");
        require(first.make<State>() == state, "Scope instance replaced another scope's value");
        std::weak_ptr<State> released;
        {
            auto temporary = root.scope();
            released = temporary.make<State>();
        }
        require(released.expired(), "Scope destruction retained instance");
        auto nested = first.scope();
        require(nested.make<State>() != state, "New scopes must not inherit scoped objects");
        auto survivor = [] {
            caramel::Container short_lived;
            short_lived.scoped<State>();
            return short_lived.scope();
        }();
        require(bool(survivor.make<State>()), "Scope lost registry after root destruction");

        std::vector<std::future<std::shared_ptr<State>>> results;
        for (int i = 0; i < 16; ++i)
            results.push_back(std::async(std::launch::async, [&] {
                auto scope = root.scope();
                auto local = scope.make<State>();
                ++local->count;
                require(scope.make<State>() == local, "Concurrent scope cache mismatch");
                return local;
            }));
        std::vector<std::shared_ptr<State>> values;
        for (auto &result : results) {
            auto local = result.get();
            require(local->count == 1, "Concurrent request state leaked");
            for (const auto &other : values)
                require(local != other, "Concurrent scopes shared instance");
            values.push_back(local);
        }
        caramel::Container failing;
        int attempts = 0;
        failing.scoped<State>([&](auto &) -> std::shared_ptr<State> {
            if (++attempts == 1)
                return {};
            return std::make_shared<State>();
        });
        auto recovery = failing.scope();
        rejects([&] { recovery.make<State>(); }, "null");
        require(bool(recovery.make<State>()), "Failed scoped factory not retried");
        require(attempts == 2, "Unexpected scoped factory attempts");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
