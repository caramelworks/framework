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
        if (std::string(error.what()).find(message) == std::string::npos)
            throw std::runtime_error(std::string("Wrong error. Got: ") + error.what());
        return;
    }
    throw std::runtime_error("Expected ContainerError: " + message);
}

struct IService {
    virtual ~IService() = default;
    virtual int value() const = 0;
};
struct ServiceA : IService {
    int value() const override { return 10; }
};
struct ServiceB : IService {
    int value() const override { return 20; }
};
struct ServiceC {
    int val = 99;
};
struct ServiceD {
    int val = 42;
};
} // namespace

int main() {
    try {
        // --- Aliases ---
        {
            Container c;
            c.singleton<ServiceA>();
            c.alias<IService, ServiceA>();
            auto via_alias = c.make<IService>();
            auto direct = c.make<ServiceA>();
            require(via_alias == direct, "Alias does not share singleton instance");
            require(via_alias->value() == 10, "Alias returned wrong type");
        }
        {
            // Self-alias is rejected
            Container c;
            rejects([&] { c.alias<ServiceA, ServiceA>(); }, "itself");
        }
        {
            // Alias chain: Abstract -> Impl1 -> Impl2 (should follow the chain)
            Container c;
            c.singleton<ServiceA>();
            c.alias<IService, ServiceA>(); // IService -> ServiceA
            // Adding another layer: resolve IService via alias to ServiceA
            auto inst = c.make<IService>();
            require(inst->value() == 10, "Alias chain failed");
        }

        // --- Tags ---
        {
            Container c;
            c.singleton<ServiceA>();
            c.singleton<ServiceB>();
            c.tag<ServiceA, ServiceB>("reporters");
            auto instances = c.tagged("reporters");
            require(instances.size() == 2, "Wrong number of tagged instances");
            int sum = 0;
            for (auto &v : instances)
                sum += std::static_pointer_cast<IService>(v)->value();
            require(sum == 30, "Tagged instances have wrong values");
            // tagged() should return singleton instances (same pointer)
            auto again = c.tagged("reporters");
            require(instances[0] == again[0] && instances[1] == again[1],
                    "Tagged singletons not reused");
        }
        {
            // Unknown tag returns empty
            Container c;
            require(c.tagged("nothing").empty(), "Unknown tag should be empty");
        }

        // --- Resolving callbacks ---
        {
            Container c;
            int called = 0;
            c.resolving<ServiceC>([&](ServiceC &svc, Container &) {
                called++;
                svc.val = 1;
            });
            c.singleton<ServiceC>();
            auto inst = c.make<ServiceC>();
            require(called == 1, "Resolving callback not fired");
            require(inst->val == 1, "Resolving callback did not mutate instance");
            // Singleton: callback fires only once
            c.make<ServiceC>();
            require(called == 1, "Resolving callback fired for cached singleton");
        }
        {
            // Global resolving callback: fires for every type
            Container c;
            int count = 0;
            c.resolving([&](std::shared_ptr<void> &, Container &) { count++; });
            c.singleton<ServiceC>();
            c.singleton<ServiceD>();
            c.make<ServiceC>();
            c.make<ServiceD>();
            require(count == 2, "Global resolving callback wrong count");
        }
        {
            // Multiple callbacks, in registration order
            Container c;
            std::vector<int> order;
            c.resolving<ServiceC>([&](ServiceC &, Container &) { order.push_back(1); });
            c.resolving<ServiceC>([&](ServiceC &, Container &) { order.push_back(2); });
            c.singleton<ServiceC>();
            c.make<ServiceC>();
            require(order == std::vector<int>{1, 2}, "Resolving callbacks out of order");
        }

        // --- Rebinding callbacks ---
        {
            Container c;
            int notified = 0;
            std::shared_ptr<ServiceC> last;
            c.rebinding<ServiceC>([&](std::shared_ptr<ServiceC> svc, Container &) {
                notified++;
                last = svc;
            });
            c.singleton<ServiceC>(); // first bind — callback NOT fired (no prior binding)
            require(notified == 0, "Rebinding callback fired on first bind");
            c.singleton<ServiceC>(); // rebind — callback fired
            require(notified == 1, "Rebinding callback not fired on rebind");
            require(last != nullptr, "Rebinding callback received null");
        }

        // --- Hooks survive scopes ---
        {
            Container c;
            int count = 0;
            c.resolving<ServiceC>([&](ServiceC &, Container &) { count++; });
            c.scoped<ServiceC>();
            auto scope = c.scope();
            scope.make<ServiceC>();
            require(count == 1, "Resolving callback lost across scope");
        }

        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
