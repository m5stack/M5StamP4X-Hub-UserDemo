#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "hub/json.hpp"

namespace hub {

class EventBus {
public:
    using Listener = std::function<void(const std::string& topic, const std::string& json)>;

    int subscribe(Listener listener);
    void unsubscribe(int id);
    void publish(const std::string& topic, const Json& data);

private:
    struct Item {
        int id;
        Listener listener;
    };
    std::mutex mutex_;
    int next_ = 1;
    std::vector<Item> items_;
};

}  // namespace hub
