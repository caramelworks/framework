#include <caramel/events.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace {
using caramel::Dispatcher;
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
struct OrderPlaced {
    int id = 0;
};
struct PaymentReceived {
    double amount = 0.0;
};
struct Logged {
    std::string message;
};
} // namespace
int main() {
    try {
        // --- Basic dispatch and listen ---
        {
            Dispatcher events;
            int received = 0;
            events.listen<OrderPlaced>([&](const OrderPlaced &e) { received = e.id; });
            require(!events.dispatch(PaymentReceived{99.0}), "wrong type delivered");
            require(received == 0, "wrong type fired listener");
            require(events.dispatch(OrderPlaced{42}), "listener not called");
            require(received == 42, "event data wrong");
        }

        // --- Multiple listeners in registration order ---
        {
            Dispatcher events;
            std::vector<int> order;
            events.listen<OrderPlaced>([&](const OrderPlaced &) { order.push_back(1); });
            events.listen<OrderPlaced>([&](const OrderPlaced &) { order.push_back(2); });
            events.dispatch(OrderPlaced{});
            require(order == std::vector<int>{1, 2}, "listener order wrong");
        }

        // --- Wildcard listeners ---
        {
            Dispatcher events;
            int any_count = 0;
            events.listen_all([&](const std::any &) { any_count++; });
            events.listen<OrderPlaced>([&](const OrderPlaced &) {});
            events.dispatch(OrderPlaced{});
            events.dispatch(PaymentReceived{});
            require(any_count == 2, "wildcard listener count wrong");
        }

        // --- forget by type ---
        {
            Dispatcher events;
            int count = 0;
            events.listen<OrderPlaced>([&](const OrderPlaced &) { count++; });
            events.dispatch(OrderPlaced{});
            events.forget<OrderPlaced>();
            events.dispatch(OrderPlaced{});
            require(count == 1, "forget type did not remove listener");
            require(events.listener_count() == 0, "listener count after forget");
        }

        // --- forget by ID ---
        {
            Dispatcher events;
            int a = 0, b = 0;
            int id_a = events.listen<OrderPlaced>([&](const OrderPlaced &) { a++; });
            events.listen<OrderPlaced>([&](const OrderPlaced &) { b++; });
            events.forget_id(id_a);
            events.dispatch(OrderPlaced{});
            require(a == 0, "forgotten listener still fired");
            require(b == 1, "sibling listener not fired");
        }

        // --- flush removes all listeners ---
        {
            Dispatcher events;
            int called = 0;
            events.listen<OrderPlaced>([&](const OrderPlaced &) { called++; });
            events.listen_all([&](const std::any &) { called++; });
            events.flush();
            require(events.listener_count() == 0, "flush did not remove listeners");
            events.dispatch(OrderPlaced{});
            require(called == 0, "listener fired after flush");
        }

        // --- Queued events ---
        {
            Dispatcher events;
            std::vector<int> log;
            events.listen<OrderPlaced>([&](const OrderPlaced &e) { log.push_back(e.id); });
            events.push(OrderPlaced{1});
            events.push(OrderPlaced{2});
            require(log.empty(), "queued events dispatched prematurely");
            require(events.has_queued(), "has_queued wrong");
            events.flush_queued();
            require(!events.has_queued(), "has_queued after flush wrong");
            require(log == (std::vector<int>{1, 2}), "queued event order wrong");
        }

        // --- Listeners pushed during flush_queued are deferred ---
        {
            Dispatcher events;
            std::vector<int> log;
            events.listen<OrderPlaced>([&](const OrderPlaced &e) {
                log.push_back(e.id);
                if (e.id == 1)
                    events.push(OrderPlaced{99}); // pushed during flush
            });
            events.push(OrderPlaced{1});
            events.flush_queued();
            require(log == (std::vector<int>{1}), "nested push delivered in same flush");
            require(events.has_queued(), "nested push not deferred");
            events.flush_queued();
            require(log == (std::vector<int>{1, 99}), "deferred push not delivered");
        }

        // --- Multiple event types ---
        {
            Dispatcher events;
            int orders = 0;
            double payments = 0;
            events.listen<OrderPlaced>([&](const OrderPlaced &e) { orders += e.id; });
            events.listen<PaymentReceived>([&](const PaymentReceived &e) { payments += e.amount; });
            events.dispatch(OrderPlaced{3});
            events.dispatch(PaymentReceived{1.5});
            events.dispatch(OrderPlaced{7});
            require(orders == 10, "multi-type order count");
            require(payments > 1.4, "multi-type payment amount");
        }

        // --- Listener mutation of event data (via captured state) ---
        {
            Dispatcher events;
            std::string result;
            events.listen<Logged>([&](const Logged &e) { result = e.message; });
            events.dispatch(Logged{"hello"});
            require(result == "hello", "event message delivery");
        }

        std::cout << "events: all tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
