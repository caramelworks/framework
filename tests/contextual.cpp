#include <caramel/container.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace {
using caramel::Container;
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
struct Contract {
    virtual ~Contract() = default;
    virtual int value() const = 0;
};
struct Default : Contract {
    int value() const override { return 1; }
};
struct Special : Contract {
    int value() const override { return 2; }
};
struct First {
    std::shared_ptr<Contract> dependency;
    explicit First(std::shared_ptr<Contract> value) : dependency(std::move(value)) {}
};
struct Second : First {
    using First::First;
};
struct Delegating : First {
    using First::First;
};
struct Nested {
    std::shared_ptr<First> first;
    explicit Nested(std::shared_ptr<First> value) : first(std::move(value)) {}
};
struct OrderA {};
struct OrderB {};
struct Ordered {
    Ordered(std::shared_ptr<OrderA>, std::shared_ptr<OrderB>) {}
};
} // namespace
int main() {
    try {
        Container services;
        services.singleton<Contract, Default>();
        services.singleton<Special>();
        services.bind<First>(Container::inject<First, Contract>());
        services.bind<Second>(Container::inject<Second, Contract>());
        services.bind<Delegating>(Container::inject<Delegating, Contract>());
        services.bind<Nested>(Container::inject<Nested, First>());
        services.when<First>().needs<Contract>().give<Special>();
        // The immediate consumer controls the context, not an outer object on the stack.
        services.when<Nested>().needs<Contract>().give<Default>();
        services.when<Delegating>().needs<Contract>().give(
            [](auto &c) { return c.template make<Contract>(); });
        auto global = services.make<Contract>();
        auto special = services.make<Special>();
        require(services.make<First>()->dependency == special,
                "Context ignored concrete singleton");
        require(services.make<First>()->dependency == special,
                "Context recreated concrete singleton");
        require(services.make<Second>()->dependency == global,
                "Context leaked to another consumer");
        require(services.make<Contract>() == global, "Context overwrote global singleton");
        require(services.make<Delegating>()->dependency == global, "Contextual delegation failed");
        require(services.make<Nested>()->first->dependency == special,
                "Outer context leaked inward");
        services.when<First>().needs<Contract>().give(
            [](auto &) { return std::shared_ptr<Contract>{}; });
        rejects([&] { services.make<First>(); }, "null");
        services.when<First>().needs<Contract>().give<Special>();
        require(services.make<First>()->dependency == special, "Context error poisoned stack");
        auto scope = services.scope();
        require(scope.make<First>()->dependency == special, "Context lost across scopes");
        rejects([&] { services.when<First>().needs<Contract>().give<Default>(); }, "frozen");

        Container recursive;
        recursive.bind<First>(Container::inject<First, Contract>());
        recursive.when<First>().needs<Contract>().give([](auto &c) {
            c.template make<First>();
            return std::make_shared<Default>();
        });
        rejects([&] { recursive.make<First>(); }, "Circular dependency");
        // A contextual factory may delegate to an uncached default binding of the same type.
        recursive.bind<Contract, Default>();
        recursive.when<First>().needs<Contract>().give<Contract>();
        require(recursive.make<First>()->dependency->value() == 1, "Uncached delegation rejected");

        Container scoped;
        scoped.scoped<Contract, Default>();
        scoped.singleton<First>(Container::inject<First, Contract>());
        scoped.when<First>().needs<Contract>().give<Special>();
        auto request = scoped.scope();
        request.make<Contract>();
        rejects([&] { request.make<First>(); }, "Singleton cannot depend");
        Container contextual_scope;
        contextual_scope.scoped<Special>();
        contextual_scope.singleton<First>(Container::inject<First, Contract>());
        contextual_scope.when<First>().needs<Contract>().give<Special>();
        auto other_request = contextual_scope.scope();
        rejects([&] { other_request.make<First>(); }, "Singleton cannot depend");

        Container order;
        std::vector<int> sequence;
        order.bind<OrderA>([&](auto &) {
            sequence.push_back(1);
            return std::make_shared<OrderA>();
        });
        order.bind<OrderB>([&](auto &) {
            sequence.push_back(2);
            return std::make_shared<OrderB>();
        });
        order.bind<Ordered>(Container::inject<Ordered, OrderA, OrderB>());
        order.make<Ordered>();
        require(sequence == std::vector<int>{1, 2},
                "Constructor dependencies resolved out of order");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
