#pragma once
#include <any>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <typeindex>
#include <vector>

namespace caramel {

// Event dispatcher. Each event is identified by its C++ type (via std::type_index).
// Listeners are callables that accept a const reference to the event.
//
// Laravel equivalents: Event::listen / Event::dispatch / Event::forget /
//   Event::subscribe / wildcard listeners.
class Dispatcher {
  public:
    Dispatcher() = default;

    // Register a typed listener for event type E.
    // The listener receives a const reference to E.
    // Returns an opaque listener ID that can be passed to forget_id().
    template <class E, class Listener>
        requires std::invocable<Listener, const E &>
    int listen(Listener listener) {
        return add_listener(typeid(E),
                            [l = std::move(listener)](const std::any &event) mutable {
                                l(std::any_cast<const E &>(event));
                            });
    }

    // Register a wildcard listener that receives every event as std::any.
    template <class Listener>
        requires std::invocable<Listener, const std::any &>
    int listen_all(Listener listener) {
        return add_listener({}, [l = std::move(listener)](const std::any &event) mutable {
            l(event);
        });
    }

    // Dispatch an event to all matching and wildcard listeners.
    // Returns true if at least one listener handled the event.
    template <class E> bool dispatch(E event) const {
        return dispatch_any(typeid(E), std::any(std::move(event)));
    }

    // Forget all listeners for event type E.
    template <class E> void forget() { forget_type(typeid(E)); }

    // Forget a specific listener by the ID returned from listen().
    void forget_id(int id);

    // Remove all listeners.
    void flush();

    // Returns the number of registered listeners (typed + wildcard).
    std::size_t listener_count() const;

    // Queue an event for later dispatch; call flush_queued() to dispatch them.
    template <class E> void push(E event) {
        push_any(typeid(E), std::any(std::move(event)));
    }

    // Dispatch all queued events in order and clear the queue.
    void flush_queued();

    // Returns true if there are pending queued events.
    bool has_queued() const;

  private:
    using ErasedListener = std::function<void(const std::any &)>;
    struct Entry {
        int id;
        std::optional<std::type_index> type; // empty = wildcard
        ErasedListener fn;
    };
    int next_id_ = 1;
    std::vector<Entry> listeners_;
    struct Queued {
        std::type_index type;
        std::any event;
    };
    std::vector<Queued> queue_;

    int add_listener(std::optional<std::type_index> type, ErasedListener fn);
    bool dispatch_any(const std::type_index &type, const std::any &event) const;
    void forget_type(const std::type_info &type);
    void push_any(std::type_index type, std::any event);
};

} // namespace caramel
