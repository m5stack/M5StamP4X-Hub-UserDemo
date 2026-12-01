#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "driver/gpio.h"

namespace hub {

class RgbPool {
public:
    static RgbPool& instance();
    int attach(gpio_num_t pin, std::function<void(std::vector<uint8_t>&)> prepare);
    void detach(int id);

private:
    struct Channel {
        ~Channel();
        void* channel         = nullptr;
        void* encoder         = nullptr;
        gpio_num_t pin        = GPIO_NUM_NC;
        gpio_num_t currentPin = GPIO_NUM_NC;
        std::atomic<int> users{0};
        bool enabled       = false;
        bool failureLogged = false;
    };

    struct Strip {
        int id         = 0;
        gpio_num_t pin = GPIO_NUM_NC;
        std::function<void(std::vector<uint8_t>&)> prepare;
        std::shared_ptr<Channel> channel;
        std::mutex useMutex;
        std::atomic<bool> active{true};
    };

    RgbPool() = default;
    std::shared_ptr<Channel> createChannel(gpio_num_t pin);
    void transmit(Strip& strip, const std::vector<uint8_t>& frame);
    void task();
    static void taskEntry(void* arg);

    bool started_ = false;
    int next_     = 1;
    std::array<std::shared_ptr<Channel>, 4> channels_;
    std::vector<std::shared_ptr<Strip>> strips_;
    void* mutex_ = nullptr;
};

}  // namespace hub
