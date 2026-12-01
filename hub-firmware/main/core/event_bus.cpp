#include "event_bus.hpp"

namespace hub {

int EventBus::subscribe(Listener listener)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int id = next_++;
    items_.push_back({id, std::move(listener)});
    return id;
}

void EventBus::unsubscribe(int id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(items_, [id](const Item& item) { return item.id == id; });
}

void EventBus::publish(const std::string& topic, const Json& data)
{
    const std::string json = data.dump();
    std::vector<Listener> listeners;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        listeners.reserve(items_.size());
        for (const Item& item : items_) listeners.push_back(item.listener);
    }
    for (const Listener& listener : listeners) listener(topic, json);
}

}  // namespace hub
