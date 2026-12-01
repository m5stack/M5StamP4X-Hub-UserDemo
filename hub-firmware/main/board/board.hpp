#pragma once

#include <cstdint>
#include <string>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "i2c_bus.h"
#include "M5IOE1.h"
#include "M5PM1.h"

namespace hub {

class Board {
public:
    esp_err_t init();
    esp_err_t setGrovePower(uint8_t port, bool enabled);
    bool grovePower(uint8_t port);
    esp_err_t setUsbPower(bool enabled);
    bool usbPower() const
    {
        return usbPower_;
    }
    esp_err_t setStatusLed(uint8_t red, uint8_t green, uint8_t blue);
    esp_err_t setManualLed(uint8_t red, uint8_t green, uint8_t blue);
    void setAutoLed();
    bool ledAuto() const
    {
        return ledAuto_;
    }
    uint8_t ledR() const
    {
        return ledR_;
    }
    uint8_t ledG() const
    {
        return ledG_;
    }
    uint8_t ledB() const
    {
        return ledB_;
    }

    i2c_master_bus_handle_t systemBus() const
    {
        return systemBus_;
    }
    i2c_bus_handle_t legacyBus() const
    {
        return legacyBus_;
    }
    uint8_t ioeVersion() const
    {
        return ioeVersion_;
    }
    uint8_t pmicHw() const
    {
        return pmicHw_;
    }
    uint8_t pmicFw() const
    {
        return pmicFw_;
    }
    const std::string& health() const
    {
        return health_;
    }

private:
    void upgradeIfNeeded();

    i2c_bus_handle_t legacyBus_        = nullptr;
    i2c_master_bus_handle_t systemBus_ = nullptr;
    M5IOE1 ioe_{};
    M5PM1 pmic_{};
    bool ready_         = false;
    uint8_t ioeVersion_ = 0;
    uint8_t pmicHw_     = 0;
    uint8_t pmicFw_     = 0;
    bool ledAuto_       = true;
    bool usbPower_      = false;
    uint8_t ledR_       = 0;
    uint8_t ledG_       = 0;
    uint8_t ledB_       = 32;
    std::string health_;
};

}  // namespace hub
