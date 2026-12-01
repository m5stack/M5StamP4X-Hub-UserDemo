#pragma once

#include <memory>
#include <string>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "hub/json.hpp"
#include "i2c_link.hpp"

namespace hub {

class PortDriver {
public:
    virtual ~PortDriver() = default;
    virtual Json metrics()
    {
        return Json::object();
    }
    virtual bool reconfigure(const Json& settings)
    {
        (void)settings;
        return false;
    }
    virtual esp_err_t action(const Json& request, Json& response, std::string& error)
    {
        (void)request;
        (void)response;
        error = "这个设备没有该操作";
        return ESP_ERR_NOT_SUPPORTED;
    }
};

std::unique_ptr<PortDriver> makeGpioDriver(const std::string& device, gpio_num_t a, gpio_num_t b, bool input,
                                           const Json& settings);
std::unique_ptr<PortDriver> makeAdcDriver(gpio_num_t pinA, gpio_num_t pinB, const Json& settings);
std::unique_ptr<PortDriver> makePwmDriver(gpio_num_t pin, const std::string& pinName, int channel, int timer,
                                          int frequency, int duty, bool servo, int angle);
std::unique_ptr<PortDriver> makeUartDriver(const std::string& device, uart_port_t uart, gpio_num_t tx, gpio_num_t rx,
                                           const Json& settings);
std::unique_ptr<PortDriver> makeI2cDriver(const std::string& device, std::unique_ptr<I2cLink> link, bool systemBus,
                                          const Json& settings);
std::unique_ptr<PortDriver> makeRgbDriver(const std::string& device, gpio_num_t pin, const Json& settings);
std::unique_ptr<PortDriver> makeChainDriver(uart_port_t uart, gpio_num_t tx, gpio_num_t rx, int baud);

}  // namespace hub
