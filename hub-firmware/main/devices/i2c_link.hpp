#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"

namespace hub {

class I2cLink {
public:
    virtual ~I2cLink()                                                           = default;
    virtual esp_err_t write(uint8_t address, const uint8_t* data, size_t length) = 0;
    virtual esp_err_t writeRead(uint8_t address, const uint8_t* writeData, size_t writeLength, uint8_t* readData,
                                size_t readLength)                               = 0;
    virtual std::vector<uint8_t> scan()                                          = 0;
};

std::unique_ptr<I2cLink> makeHardwareI2c(i2c_master_bus_handle_t bus, uint32_t frequency, bool systemBus);
std::unique_ptr<I2cLink> makeSoftwareI2c(gpio_num_t sda, gpio_num_t scl, uint32_t frequency);

}  // namespace hub
