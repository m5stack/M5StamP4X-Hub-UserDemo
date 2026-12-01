#include "power.hpp"

#include <memory>

#include "esp_log.h"
#include "ina226_interface.h"

namespace hub {
namespace {
constexpr const char* TAG = "power";
}

void PowerMonitor::start(i2c_master_bus_handle_t bus)
{
    try {
        auto* device = new INA226(bus, 0x40, 100000);
        device->Calibrate(5, 10);
        device_ = device;
        ready_  = true;
        ESP_LOGI(TAG, "INA226 ready");
    } catch (const std::exception& error) {
        ESP_LOGW(TAG, "INA226 unavailable: %s", error.what());
    }
}

Json PowerMonitor::status()
{
    std::lock_guard<std::mutex> lock(mutex_);
    Json json     = Json::object();
    json["ready"] = Json::boolean(ready_);
    if (!ready_ || device_ == nullptr) return json;
    auto* device       = static_cast<INA226*>(device_);
    json["bus_mv"]     = Json::number(device->GetBusVoltage_mV());
    json["shunt_uv"]   = Json::number(device->GetShuntVoltage_uV());
    json["current_ua"] = Json::number(device->GetCurrent_uA());
    json["power_uw"]   = Json::number(device->GetPower_uW());
    return json;
}

}  // namespace hub
