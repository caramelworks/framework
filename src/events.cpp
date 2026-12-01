#include <caramel/events.hpp>
#include <algorithm>

namespace caramel {

int Dispatcher::add_listener(std::optional<std::type_index> type, ErasedListener fn) {
    int id = next_id_++;
    listeners_.push_back({id, std::move(type), std::move(fn)});
    return id;
}

bool Dispatcher::dispatch_any(const std::type_index &type, const std::any &event) const {
    bool handled = false;
    for (const auto &entry : listeners_) {
        // Typed listener must match; wildcard (empty type) always fires.
        if (!entry.type || *entry.type == type) {
            entry.fn(event);
            handled = true;
        }
    }
    return handled;
}

void Dispatcher::forget_id(int id) {
    auto it = std::ranges::find_if(listeners_, [id](const Entry &e) { return e.id == id; });
    if (it != listeners_.end())
        listeners_.erase(it);
}

void Dispatcher::forget_type(const std::type_info &type) {
    std::type_index key(type);
    std::erase_if(listeners_,
                  [&key](const Entry &e) { return e.type && *e.type == key; });
}

void Dispatcher::flush() { listeners_.clear(); }

std::size_t Dispatcher::listener_count() const { return listeners_.size(); }

void Dispatcher::push_any(std::type_index type, std::any event) {
    queue_.push_back({std::move(type), std::move(event)});
}

void Dispatcher::flush_queued() {
    // Move the queue out first so listeners pushed during flush are deferred.
    auto pending = std::move(queue_);
    queue_.clear();
    for (auto &q : pending)
        dispatch_any(q.type, q.event);
}

bool Dispatcher::has_queued() const { return !queue_.empty(); }

} // namespace caramel
