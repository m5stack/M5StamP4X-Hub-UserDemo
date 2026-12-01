#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "board/board.hpp"
#include "config_store.hpp"
#include "devices/drivers.hpp"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "event_bus.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hub/json.hpp"

namespace hub {

class PortEngine {
public:
    esp_err_t init(Board* board, ConfigStore* config, EventBus* events);
    esp_err_t applyAll(std::string* error);
    Json state() const;
    Json portState(int id) const;
    esp_err_t setPort(const Json& patch, std::string* error);
    esp_err_t powerOffAll(std::string* error);
    esp_err_t action(int id, const Json& request, Json& response, std::string* error);

private:
    struct Runtime {
        std::shared_ptr<PortDriver> driver;
        std::unique_ptr<I2cLink> link;
        std::string mode = "off";
        std::string device;
        std::string error;
        std::vector<std::string> warnings;
        Json cachedMetrics = Json::object();
        bool power         = false;
        bool autoRead      = true;
        std::string hwSignature;
        std::mutex ioMutex;
        uint8_t consecutiveErrors = 0;
        int64_t nextPollMs        = 0;
        bool gpioInterrupts       = false;
    };

    enum class PollLane { Fast, Slow };

    struct SlowTaskArg {
        PortEngine* engine = nullptr;
        int id             = 0;
    };

    void fastPoll();
    void slowPoll(int id);
    void pollPort(int id, PollLane lane);
    static void fastEntry(void* arg);
    static void slowEntry(void* arg);
    static void IRAM_ATTR gpioIsrEntry(void* arg);
    void markStateDirty();
    void publishState(bool force);
    bool configureGpioInterrupts(int id, bool enabled);
    void releaseExtraBus();
    esp_err_t startPort(int id, const PortConfig& config, const struct PortAssignment& plan, std::string* error);

    Board* board_        = nullptr;
    ConfigStore* config_ = nullptr;
    EventBus* events_    = nullptr;
    mutable std::mutex mutex_;
    std::mutex applyMutex_;
    mutable std::mutex publishMutex_;
    Runtime ports_[16];
    i2c_master_bus_handle_t extraBus_ = nullptr;
    int extraOwner_                   = -1;
    TaskHandle_t fastTask_            = nullptr;
    SlowTaskArg slowArgs_[16];
    std::string publishedState_;
    int64_t lastPublishMs_ = 0;
    std::atomic<bool> stateDirty_{true};
};

}  // namespace hub
