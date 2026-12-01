#include "i2c_link.hpp"

#include <unordered_map>

#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace hub {
namespace {

class HardwareI2c : public I2cLink {
public:
    HardwareI2c(i2c_master_bus_handle_t bus, uint32_t frequency, bool systemBus)
        : bus_(bus), frequency_(frequency), systemBus_(systemBus)
    {
    }

    ~HardwareI2c() override
    {
        for (auto& item : devices_) {
            if (item.second != nullptr) i2c_master_bus_rm_device(item.second);
        }
    }

    esp_err_t write(uint8_t address, const uint8_t* data, size_t length) override
    {
        i2c_master_dev_handle_t device = nullptr;
        const esp_err_t err            = deviceFor(address, &device);
        if (err != ESP_OK) return err;
        return i2c_master_transmit(device, data, length, 50);
    }

    esp_err_t writeRead(uint8_t address, const uint8_t* writeData, size_t writeLength, uint8_t* readData,
                        size_t readLength) override
    {
        i2c_master_dev_handle_t device = nullptr;
        const esp_err_t err            = deviceFor(address, &device);
        if (err != ESP_OK) return err;
        if (writeLength == 0) return i2c_master_receive(device, readData, readLength, 80);
        // M5 STM32-based units (8Encoder, 8Angle, 4Relay...) ignore a repeated START, so send the register
        // with a STOP, give the MCU a moment to load it, then read. Plain sensors accept this as well.
        const esp_err_t written = i2c_master_transmit(device, writeData, writeLength, 50);
        if (written != ESP_OK) return written;
        esp_rom_delay_us(300);
        return i2c_master_receive(device, readData, readLength, 80);
    }

    std::vector<uint8_t> scan() override
    {
        std::vector<uint8_t> found;
        for (uint8_t address = 1; address < 127; ++address) {
            if (i2c_master_probe(bus_, address, 20) == ESP_OK) found.push_back(address);
        }
        return found;
    }

private:
    esp_err_t deviceFor(uint8_t address, i2c_master_dev_handle_t* out)
    {
        const auto it = devices_.find(address);
        if (it != devices_.end()) {
            *out = it->second;
            return ESP_OK;
        }
        i2c_device_config_t config     = {};
        config.dev_addr_length         = I2C_ADDR_BIT_LEN_7;
        config.device_address          = address;
        config.scl_speed_hz            = frequency_;
        i2c_master_dev_handle_t device = nullptr;
        const esp_err_t err            = i2c_master_bus_add_device(bus_, &config, &device);
        if (err != ESP_OK) return err;
        devices_[address] = device;
        *out              = device;
        return ESP_OK;
    }

    i2c_master_bus_handle_t bus_;
    uint32_t frequency_;
    bool systemBus_;
    std::unordered_map<uint8_t, i2c_master_dev_handle_t> devices_;
};

class SoftwareI2c : public I2cLink {
public:
    SoftwareI2c(gpio_num_t sda, gpio_num_t scl, uint32_t frequency) : sda_(sda), scl_(scl)
    {
        delayUs_             = frequency >= 400000 ? 1 : 5;
        gpio_config_t config = {};
        config.pin_bit_mask  = (1ULL << sda_) | (1ULL << scl_);
        config.mode          = GPIO_MODE_INPUT_OUTPUT_OD;
        config.pull_up_en    = GPIO_PULLUP_ENABLE;
        config.pull_down_en  = GPIO_PULLDOWN_DISABLE;
        config.intr_type     = GPIO_INTR_DISABLE;
        gpio_config(&config);
        gpio_set_level(sda_, 1);
        gpio_set_level(scl_, 1);
    }

    esp_err_t write(uint8_t address, const uint8_t* data, size_t length) override
    {
        if (!start()) return ESP_FAIL;
        if (!writeByte(static_cast<uint8_t>(address << 1))) return nack();
        for (size_t i = 0; i < length; ++i) {
            if (!writeByte(data[i])) return nack();
        }
        stop();
        return ESP_OK;
    }

    esp_err_t writeRead(uint8_t address, const uint8_t* writeData, size_t writeLength, uint8_t* readData,
                        size_t readLength) override
    {
        if (writeLength > 0) {
            const esp_err_t err = write(address, writeData, writeLength);
            if (err != ESP_OK) return err;
            esp_rom_delay_us(300);
        }
        if (!start()) return ESP_FAIL;
        if (!writeByte(static_cast<uint8_t>((address << 1) | 1))) return nack();
        for (size_t i = 0; i < readLength; ++i) readData[i] = readByte(i + 1 < readLength);
        stop();
        return ESP_OK;
    }

    std::vector<uint8_t> scan() override
    {
        std::vector<uint8_t> found;
        for (uint8_t address = 1; address < 127; ++address) {
            if (!start()) continue;
            const bool ack = writeByte(static_cast<uint8_t>(address << 1));
            stop();
            if (ack) found.push_back(address);
        }
        return found;
    }

private:
    void hold() const
    {
        esp_rom_delay_us(delayUs_);
    }
    bool waitHigh() const
    {
        gpio_set_level(scl_, 1);
        for (int i = 0; i < 1000; ++i) {
            if (gpio_get_level(scl_) == 1) return true;
            esp_rom_delay_us(5);
        }
        return false;
    }
    bool start()
    {
        gpio_set_level(sda_, 1);
        if (!waitHigh()) return false;
        hold();
        gpio_set_level(sda_, 0);
        hold();
        gpio_set_level(scl_, 0);
        return true;
    }
    void stop()
    {
        gpio_set_level(sda_, 0);
        hold();
        waitHigh();
        hold();
        gpio_set_level(sda_, 1);
        hold();
    }
    bool writeByte(uint8_t value)
    {
        for (int bit = 7; bit >= 0; --bit) {
            gpio_set_level(sda_, (value >> bit) & 1);
            hold();
            if (!waitHigh()) return false;
            hold();
            gpio_set_level(scl_, 0);
        }
        gpio_set_level(sda_, 1);
        hold();
        if (!waitHigh()) return false;
        const bool ack = gpio_get_level(sda_) == 0;
        gpio_set_level(scl_, 0);
        return ack;
    }
    uint8_t readByte(bool ack)
    {
        uint8_t value = 0;
        gpio_set_level(sda_, 1);
        for (int bit = 7; bit >= 0; --bit) {
            hold();
            waitHigh();
            if (gpio_get_level(sda_) != 0) value |= static_cast<uint8_t>(1 << bit);
            gpio_set_level(scl_, 0);
        }
        gpio_set_level(sda_, ack ? 0 : 1);
        hold();
        waitHigh();
        gpio_set_level(scl_, 0);
        gpio_set_level(sda_, 1);
        return value;
    }
    esp_err_t nack()
    {
        stop();
        return ESP_FAIL;
    }

    gpio_num_t sda_;
    gpio_num_t scl_;
    uint32_t delayUs_ = 5;
};

}  // namespace

std::unique_ptr<I2cLink> makeHardwareI2c(i2c_master_bus_handle_t bus, uint32_t frequency, bool systemBus)
{
    return std::make_unique<HardwareI2c>(bus, frequency == 0 ? 100000 : frequency, systemBus);
}

std::unique_ptr<I2cLink> makeSoftwareI2c(gpio_num_t sda, gpio_num_t scl, uint32_t frequency)
{
    return std::make_unique<SoftwareI2c>(sda, scl, frequency);
}

}  // namespace hub
