#include "drivers.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <mutex>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hub/custom_proto.hpp"
#include "util.hpp"

namespace hub {
namespace {

bool reserved(bool systemBus, uint8_t address)
{
    return systemBus && (address == 0x40 || address == 0x4F || address == 0x6E);
}

class I2cDriver : public PortDriver {
public:
    I2cDriver(std::unique_ptr<I2cLink> link, bool systemBus) : link_(std::move(link)), systemBus_(systemBus)
    {
    }

    Json metrics() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Json json = Json::object();
        if (hasScan_) {
            Json addresses = Json::array();
            for (uint8_t addr : lastScan_) addresses.push(Json::number(addr));
            json["addresses"] = std::move(addresses);
        }
        return json;
    }

    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string name = request["action"].asString(request["name"].asString("scan"));
        if (name == "scan") {
            lastScan_      = link_->scan();
            hasScan_       = true;
            lastScanAtMs_  = esp_timer_get_time() / 1000;
            Json addresses = Json::array();
            for (uint8_t address : lastScan_) {
                Json item       = Json::object();
                item["address"] = Json::number(address);
                item["system"]  = Json::boolean(reserved(systemBus_, address));
                addresses.push(std::move(item));
            }
            response["addresses"] = std::move(addresses);
            return ESP_OK;
        }
        const int address = request["address"].asInt(-1);
        if (address < 1 || address > 126) {
            error = "I2C 地址无效";
            return ESP_ERR_INVALID_ARG;
        }
        if (reserved(systemBus_, static_cast<uint8_t>(address))) {
            error = "该地址属于板上的 INA226、M5IOE1 或 M5PM1";
            return ESP_ERR_INVALID_STATE;
        }
        std::vector<uint8_t> payload;
        if (const Json* data = request.find("data"); data && data->isArray()) {
            for (const Json& item : data->items()) payload.push_back(static_cast<uint8_t>(item.asInt()));
        } else if (request.find("hex") != nullptr && !parseHex(request["hex"].asString(), payload)) {
            error = "hex 格式不正确";
            return ESP_ERR_INVALID_ARG;
        }
        if (name == "write") {
            const esp_err_t err = link_->write(static_cast<uint8_t>(address), payload.data(), payload.size());
            if (err != ESP_OK) error = "I2C 写失败";
            return err;
        }
        if (name == "read") {
            const int length = request["length"].asInt(1);
            if (length < 1 || length > 64) {
                error = "读取长度超出范围";
                return ESP_ERR_INVALID_ARG;
            }
            std::vector<uint8_t> incoming(static_cast<size_t>(length));
            const esp_err_t err = link_->writeRead(static_cast<uint8_t>(address), payload.data(), payload.size(),
                                                   incoming.data(), incoming.size());
            if (err != ESP_OK) {
                error = "I2C 读失败";
                return err;
            }
            response["hex"] = Json::string(toHex(incoming.data(), incoming.size()));
            return ESP_OK;
        }
        return PortDriver::action(request, response, error);
    }

protected:
    I2cLink* link()
    {
        return link_.get();
    }
    bool systemBus() const
    {
        return systemBus_;
    }
    std::mutex& busMutex()
    {
        return mutex_;
    }
    Json noResponse(uint8_t expected)
    {
        const int64_t now = esp_timer_get_time() / 1000;
        if (!hasScan_ || now - lastScanAtMs_ >= 5000) {
            lastScan_     = link_->scan();
            hasScan_      = true;
            lastScanAtMs_ = now;
        }
        Json found = Json::array();
        std::string list;
        for (uint8_t address : lastScan_) {
            found.push(Json::number(address));
            if (!list.empty()) list += ", ";
            char text[8];
            std::snprintf(text, sizeof(text), "0x%02x", address);
            list += text;
        }
        char expectedText[8];
        std::snprintf(expectedText, sizeof(expectedText), "0x%02x", expected);
        std::string message = expectedText;
        if (lastScan_.empty()) {
            message += " 无响应（总线上没有设备，检查线缆和 5V 供电）";
        } else {
            message += " 无响应（总线上：" + list + "）";
        }
        Json json                 = Json::object();
        json["error"]             = Json::string(message);
        json["found"]             = std::move(found);
        const std::string suggest = identifyBarometer();
        if (!suggest.empty()) json["suggest"] = Json::string(suggest);
        return json;
    }

    // 0x76/0x77 is shared by several barometers; read the ID register so the UI can offer the right one.
    std::string identifyBarometer()
    {
        for (uint8_t address : lastScan_) {
            if (address != 0x76 && address != 0x77) continue;
            uint8_t reg           = 0xD0;
            uint8_t id            = 0;
            const bool chipIdRead = link_->writeRead(address, &reg, 1, &id, 1) == ESP_OK;
            const uint8_t chipId  = id;
            if (chipIdRead && chipId == 0x61) return "m5.unit.envpro";

            reg = 0x0D;
            if (link_->writeRead(address, &reg, 1, &id, 1) == ESP_OK && (id & 0xF0) == 0x10) return "m5.unit.spa06";
            if (chipIdRead && (chipId == 0x56 || chipId == 0x57 || chipId == 0x58)) return "m5.unit.bmp280";
        }
        return "";
    }

private:
    std::mutex mutex_;
    std::unique_ptr<I2cLink> link_;
    bool systemBus_;
    bool hasScan_ = false;
    std::vector<uint8_t> lastScan_;
    int64_t lastScanAtMs_ = 0;
};

class Sht3xDriver : public I2cDriver {
public:
    using I2cDriver::I2cDriver;
    Json metrics() override
    {
        uint8_t command[2] = {0x24, 0x00};
        link()->write(0x44, command, 2);
        vTaskDelay(pdMS_TO_TICKS(20));
        uint8_t data[6] = {};
        Json json       = Json::object();
        if (link()->writeRead(0x44, nullptr, 0, data, 6) != ESP_OK) return noResponse(0x44);
        if (sensirionCrc(data, 2) != data[2]) {
            json["error"] = Json::string("SHT3x 数据校验失败");
            return json;
        }
        const int rawT        = (data[0] << 8) | data[1];
        const int rawH        = (data[3] << 8) | data[4];
        json["temperature_c"] = Json::number(-45.0 + 175.0 * rawT / 65535.0);
        json["humidity"]      = Json::number(100.0 * rawH / 65535.0);
        return json;
    }
};

class Sht4xDriver : public I2cDriver {
public:
    using I2cDriver::I2cDriver;
    Json metrics() override
    {
        const uint8_t command = 0xFD;
        link()->write(0x44, &command, 1);
        vTaskDelay(pdMS_TO_TICKS(10));
        uint8_t data[6] = {};
        Json json       = Json::object();
        if (link()->writeRead(0x44, nullptr, 0, data, 6) != ESP_OK) return noResponse(0x44);
        const int rawT        = (data[0] << 8) | data[1];
        const int rawH        = (data[3] << 8) | data[4];
        json["temperature_c"] = Json::number(-45.0 + 175.0 * rawT / 65535.0);
        json["humidity"]      = Json::number(-6.0 + 125.0 * rawH / 65535.0);
        return json;
    }
};

class Aht20Driver : public I2cDriver {
public:
    explicit Aht20Driver(std::unique_ptr<I2cLink> link, bool systemBus) : I2cDriver(std::move(link), systemBus)
    {
        const uint8_t init[3] = {0xBE, 0x08, 0x00};
        this->link()->write(0x38, init, 3);
    }
    Json metrics() override
    {
        const uint8_t command[3] = {0xAC, 0x33, 0x00};
        link()->write(0x38, command, 3);
        vTaskDelay(pdMS_TO_TICKS(80));
        uint8_t data[6] = {};
        Json json       = Json::object();
        if (link()->writeRead(0x38, nullptr, 0, data, 6) != ESP_OK) return noResponse(0x38);
        const uint32_t rawH =
            (static_cast<uint32_t>(data[1]) << 12) | (static_cast<uint32_t>(data[2]) << 4) | (data[3] >> 4);
        const uint32_t rawT =
            (static_cast<uint32_t>(data[3] & 0x0F) << 16) | (static_cast<uint32_t>(data[4]) << 8) | data[5];
        json["humidity"]      = Json::number(rawH * 100.0 / 1048576.0);
        json["temperature_c"] = Json::number(rawT * 200.0 / 1048576.0 - 50.0);
        return json;
    }
};

class Bmp280Driver : public I2cDriver {
public:
    Bmp280Driver(std::unique_ptr<I2cLink> link, bool systemBus, uint8_t address)
        : I2cDriver(std::move(link), systemBus), address_(address)
    {
        uint8_t reg     = 0x88;
        uint8_t cal[24] = {};
        if (this->link()->writeRead(address_, &reg, 1, cal, sizeof(cal)) != ESP_OK) return;
        digT1_ = static_cast<uint16_t>(cal[0] | (cal[1] << 8));
        digT2_ = static_cast<int16_t>(cal[2] | (cal[3] << 8));
        digT3_ = static_cast<int16_t>(cal[4] | (cal[5] << 8));
        digP1_ = static_cast<uint16_t>(cal[6] | (cal[7] << 8));
        digP2_ = static_cast<int16_t>(cal[8] | (cal[9] << 8));
        digP3_ = static_cast<int16_t>(cal[10] | (cal[11] << 8));
        digP4_ = static_cast<int16_t>(cal[12] | (cal[13] << 8));
        digP5_ = static_cast<int16_t>(cal[14] | (cal[15] << 8));
        digP6_ = static_cast<int16_t>(cal[16] | (cal[17] << 8));
        digP7_ = static_cast<int16_t>(cal[18] | (cal[19] << 8));
        digP8_ = static_cast<int16_t>(cal[20] | (cal[21] << 8));
        digP9_ = static_cast<int16_t>(cal[22] | (cal[23] << 8));
        ready_ = digT1_ != 0;
    }
    Json metrics() override
    {
        Json json = Json::object();
        if (!ready_) return noResponse(address_);
        const uint8_t ctrl[2] = {0xF4, 0x25};
        link()->write(address_, ctrl, 2);
        vTaskDelay(pdMS_TO_TICKS(10));
        const uint8_t reg = 0xF7;
        uint8_t data[6]   = {};
        if (link()->writeRead(address_, &reg, 1, data, 6) != ESP_OK) return noResponse(address_);
        const int32_t adcP    = (data[0] << 12) | (data[1] << 4) | (data[2] >> 4);
        const int32_t adcT    = (data[3] << 12) | (data[4] << 4) | (data[5] >> 4);
        const int32_t temp    = compensateTemperature(adcT);
        json["temperature_c"] = Json::number(temp / 100.0);
        json["pressure_pa"]   = Json::number(compensatePressure(adcP));
        return json;
    }

private:
    int32_t compensateTemperature(int32_t adc)
    {
        const int32_t var1 = ((((adc >> 3) - (static_cast<int32_t>(digT1_) << 1))) * digT2_) >> 11;
        const int32_t var2 = (((((adc >> 4) - digT1_) * ((adc >> 4) - digT1_)) >> 12) * digT3_) >> 14;
        tFine_             = var1 + var2;
        return (tFine_ * 5 + 128) >> 8;
    }
    uint32_t compensatePressure(int32_t adc)
    {
        int64_t var1 = static_cast<int64_t>(tFine_) - 128000;
        int64_t var2 = var1 * var1 * digP6_;
        var2         = var2 + ((var1 * digP5_) << 17);
        var2         = var2 + (static_cast<int64_t>(digP4_) << 35);
        var1         = ((var1 * var1 * digP3_) >> 8) + ((var1 * digP2_) << 12);
        var1         = (((static_cast<int64_t>(1) << 47) + var1) * digP1_) >> 33;
        if (var1 == 0) return 0;
        int64_t p = 1048576 - adc;
        p         = (((p << 31) - var2) * 3125) / var1;
        var1      = (static_cast<int64_t>(digP9_) * (p >> 13) * (p >> 13)) >> 25;
        var2      = (static_cast<int64_t>(digP8_) * p) >> 19;
        p         = ((p + var1 + var2) >> 8) + (static_cast<int64_t>(digP7_) << 4);
        return static_cast<uint32_t>(p / 256);
    }
    uint8_t address_;
    bool ready_     = false;
    uint16_t digT1_ = 0;
    int16_t digT2_ = 0, digT3_ = 0;
    uint16_t digP1_ = 0;
    int16_t digP2_ = 0, digP3_ = 0, digP4_ = 0, digP5_ = 0, digP6_ = 0, digP7_ = 0, digP8_ = 0, digP9_ = 0;
    int32_t tFine_ = 0;
};

class Spa06Driver : public I2cDriver {
public:
    Spa06Driver(std::unique_ptr<I2cLink> link, bool systemBus, uint8_t address)
        : I2cDriver(std::move(link), systemBus), address_(address)
    {
        ready_ = init();
    }

    Json metrics() override
    {
        if (!ready_) return noResponse(address_);

        uint8_t status    = 0;
        uint8_t statusReg = 0x08;
        if (link()->writeRead(address_, &statusReg, 1, &status, 1) != ESP_OK) return noResponse(address_);
        if ((status & 0x30) != 0x30) {
            vTaskDelay(pdMS_TO_TICKS(20));
            if (link()->writeRead(address_, &statusReg, 1, &status, 1) != ESP_OK || (status & 0x30) != 0x30) {
                Json json     = Json::object();
                json["error"] = Json::string("SPA06 数据尚未就绪");
                return json;
            }
        }

        const uint8_t reg = 0x00;
        uint8_t raw[6]    = {};
        if (link()->writeRead(address_, &reg, 1, raw, sizeof(raw)) != ESP_OK) return noResponse(address_);

        const int32_t pressureRaw =
            static_cast<int32_t>((static_cast<uint32_t>(raw[0]) << 16) | (static_cast<uint32_t>(raw[1]) << 8) | raw[2]);
        const int32_t temperatureRaw =
            static_cast<int32_t>((static_cast<uint32_t>(raw[3]) << 16) | (static_cast<uint32_t>(raw[4]) << 8) | raw[5]);
        const int32_t pressureSigned    = (pressureRaw & 0x800000) ? pressureRaw - 0x1000000 : pressureRaw;
        const int32_t temperatureSigned = (temperatureRaw & 0x800000) ? temperatureRaw - 0x1000000 : temperatureRaw;

        // PRS_CFG uses 16x oversampling and CFG_REG.P_SHIFT; TMP_CFG uses 8x.
        constexpr double kPressureScale    = 253952.0;
        constexpr double kTemperatureScale = 7864320.0;
        const double pressureScaled        = pressureSigned / kPressureScale;
        const double temperatureScaled     = temperatureSigned / kTemperatureScale;
        double pressure = c00_ + pressureScaled * (c10_ + pressureScaled * (c20_ + pressureScaled * c30_));
        pressure += temperatureScaled * c01_ + temperatureScaled * pressureScaled * (c11_ + pressureScaled * c21_);
        pressure /= 100.0;  // Pa -> hPa
        const double temperature = c0_ * 0.5 + c1_ * temperatureScaled;

        Json json             = Json::object();
        json["temperature_c"] = Json::number(temperature);
        json["pressure_hpa"]  = Json::number(pressure);
        return json;
    }

private:
    bool readRegister(uint8_t reg, uint8_t* data, size_t length)
    {
        return link()->writeRead(address_, &reg, 1, data, length) == ESP_OK;
    }

    bool writeRegister(uint8_t reg, uint8_t value)
    {
        const uint8_t bytes[2] = {reg, value};
        return link()->write(address_, bytes, sizeof(bytes)) == ESP_OK;
    }

    bool init()
    {
        uint8_t id = 0;
        if (!readRegister(0x0D, &id, 1) || (id & 0xF0) != 0x10) return false;

        uint8_t status = 0;
        for (int attempt = 0; attempt < 5 && (status & 0x80) == 0; ++attempt) {
            vTaskDelay(pdMS_TO_TICKS(20));
            if (!readRegister(0x08, &status, 1)) return false;
        }
        if ((status & 0x80) == 0) return false;

        uint8_t coefficients[18] = {};
        if (!readRegister(0x10, coefficients, sizeof(coefficients))) return false;
        c0_ = static_cast<int32_t>((static_cast<uint32_t>(coefficients[0]) << 4) |
                                   (static_cast<uint32_t>(coefficients[1]) >> 4));
        if (c0_ & 0x800) c0_ -= 0x1000;
        c1_ = static_cast<int32_t>(((static_cast<uint32_t>(coefficients[1]) & 0x0F) << 8) | coefficients[2]);
        if (c1_ & 0x800) c1_ -= 0x1000;
        c00_ = static_cast<int32_t>((static_cast<uint32_t>(coefficients[3]) << 12) |
                                    (static_cast<uint32_t>(coefficients[4]) << 4) |
                                    (static_cast<uint32_t>(coefficients[5]) >> 4));
        if (c00_ & 0x80000) c00_ -= 0x100000;
        c10_ = static_cast<int32_t>(((static_cast<uint32_t>(coefficients[5]) & 0x0F) << 16) |
                                    (static_cast<uint32_t>(coefficients[6]) << 8) | coefficients[7]);
        if (c10_ & 0x80000) c10_ -= 0x100000;
        c01_ = static_cast<int16_t>((coefficients[8] << 8) | coefficients[9]);
        c11_ = static_cast<int16_t>((coefficients[10] << 8) | coefficients[11]);
        c20_ = static_cast<int16_t>((coefficients[12] << 8) | coefficients[13]);
        c21_ = static_cast<int16_t>((coefficients[14] << 8) | coefficients[15]);
        c30_ = static_cast<int16_t>((coefficients[16] << 8) | coefficients[17]);

        // 4 Hz continuous pressure+temperature, 16x pressure, 8x temperature.
        if (!writeRegister(0x06, 0x24)) return false;
        if (!writeRegister(0x07, 0xA3)) return false;
        if (!writeRegister(0x09, 0x04)) return false;  // P_SHIFT for >8x pressure OSR.
        if (!writeRegister(0x08, 0x07)) return false;
        vTaskDelay(pdMS_TO_TICKS(120));
        return true;
    }

    uint8_t address_;
    bool ready_  = false;
    int32_t c0_  = 0;
    int32_t c1_  = 0;
    int32_t c00_ = 0;
    int32_t c10_ = 0;
    int16_t c01_ = 0;
    int16_t c11_ = 0;
    int16_t c20_ = 0;
    int16_t c21_ = 0;
    int16_t c30_ = 0;
};

class Bme688Driver : public I2cDriver {
public:
    Bme688Driver(std::unique_ptr<I2cLink> link, bool systemBus, uint8_t address)
        : I2cDriver(std::move(link), systemBus), address_(address)
    {
        ready_ = init();
    }

    Json metrics() override
    {
        Json json = Json::object();
        if (!ready_) return noResponse(address_);
        if (!startMeasurement()) return noResponse(address_);

        uint8_t status = 0;
        bool newData   = false;
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (!readRegister(0x1D, &status, 1)) return noResponse(address_);
            if ((status & 0x80) != 0) {
                newData = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (!newData) {
            json["error"] = Json::string("BME688 数据尚未就绪");
            return json;
        }

        uint8_t data[17] = {};
        if (!readRegister(0x1D, data, sizeof(data))) return noResponse(address_);

        const uint32_t pressureRaw =
            (static_cast<uint32_t>(data[2]) << 12) | (static_cast<uint32_t>(data[3]) << 4) | (data[4] >> 4);
        const uint32_t temperatureRaw =
            (static_cast<uint32_t>(data[5]) << 12) | (static_cast<uint32_t>(data[6]) << 4) | (data[7] >> 4);
        const uint16_t humidityRaw = static_cast<uint16_t>((static_cast<uint16_t>(data[8]) << 8) | data[9]);
        const uint16_t gasRaw      = static_cast<uint16_t>((static_cast<uint16_t>(data[15]) << 2) | (data[16] >> 6));
        const uint8_t gasRange     = data[16] & 0x0F;

        json["temperature_c"] = Json::number(calculateTemperature(temperatureRaw));
        json["humidity"]      = Json::number(calculateHumidity(humidityRaw));
        json["pressure_hpa"]  = Json::number(calculatePressure(pressureRaw) / 100.0f);
        if ((data[16] & 0x30) == 0x30) {
            json["gas_kohm"] = Json::number(calculateGasResistanceHigh(gasRaw, gasRange) / 1000.0f);
        }
        return json;
    }

private:
    static uint16_t concatBytes(uint8_t msb, uint8_t lsb)
    {
        return static_cast<uint16_t>((static_cast<uint16_t>(msb) << 8) | lsb);
    }

    bool readRegister(uint8_t reg, uint8_t* data, size_t length)
    {
        return link()->writeRead(address_, &reg, 1, data, length) == ESP_OK;
    }

    bool writeRegister(uint8_t reg, uint8_t value)
    {
        const uint8_t bytes[2] = {reg, value};
        return link()->write(address_, bytes, sizeof(bytes)) == ESP_OK;
    }

    bool init()
    {
        uint8_t chipId = 0;
        if (!readRegister(0xD0, &chipId, 1) || chipId != 0x61) return false;

        uint8_t variantId = 0;
        if (!readRegister(0xF0, &variantId, 1) || variantId != 0x01) return false;

        uint8_t coeff1[23] = {};
        uint8_t coeff2[14] = {};
        uint8_t coeff3[5]  = {};
        if (!readRegister(0x8A, coeff1, sizeof(coeff1)) || !readRegister(0xE1, coeff2, sizeof(coeff2)) ||
            !readRegister(0x00, coeff3, sizeof(coeff3))) {
            return false;
        }

        parT1_  = concatBytes(coeff2[9], coeff2[8]);
        parT2_  = static_cast<int16_t>(concatBytes(coeff1[1], coeff1[0]));
        parT3_  = static_cast<int8_t>(coeff1[2]);
        parP1_  = concatBytes(coeff1[5], coeff1[4]);
        parP2_  = static_cast<int16_t>(concatBytes(coeff1[7], coeff1[6]));
        parP3_  = static_cast<int8_t>(coeff1[8]);
        parP4_  = static_cast<int16_t>(concatBytes(coeff1[11], coeff1[10]));
        parP5_  = static_cast<int16_t>(concatBytes(coeff1[13], coeff1[12]));
        parP6_  = static_cast<int8_t>(coeff1[15]);
        parP7_  = static_cast<int8_t>(coeff1[14]);
        parP8_  = static_cast<int16_t>(concatBytes(coeff1[19], coeff1[18]));
        parP9_  = static_cast<int16_t>(concatBytes(coeff1[21], coeff1[20]));
        parP10_ = coeff1[22];

        parH2_ = static_cast<uint16_t>((static_cast<uint16_t>(coeff2[0]) << 4) | (coeff2[1] >> 4));
        parH1_ = static_cast<uint16_t>((static_cast<uint16_t>(coeff2[2]) << 4) | (coeff2[1] & 0x0F));
        parH3_ = static_cast<int8_t>(coeff2[3]);
        parH4_ = static_cast<int8_t>(coeff2[4]);
        parH5_ = static_cast<int8_t>(coeff2[5]);
        parH6_ = coeff2[6];
        parH7_ = static_cast<int8_t>(coeff2[7]);

        parGh2_ = static_cast<int16_t>(concatBytes(coeff2[11], coeff2[10]));
        parGh1_ = static_cast<int8_t>(coeff2[12]);
        parGh3_ = static_cast<int8_t>(coeff2[13]);

        resHeatVal_   = static_cast<int8_t>(coeff3[0]);
        resHeatRange_ = static_cast<uint8_t>((coeff3[2] & 0x30) / 16);
        rangeSwErr_   = static_cast<int8_t>(static_cast<int8_t>(coeff3[4] & 0xF0) / 16);

        return parT1_ != 0 && parP1_ != 0;
    }

    bool startMeasurement()
    {
        constexpr uint16_t kAmbientTemperatureC = 25;
        constexpr uint16_t kHeaterTemperatureC  = 320;
        if (!writeRegister(0x72, 0x01)) return false;  // Humidity 1x.
        if (!writeRegister(0x74, 0x54)) return false;  // Sleep with temperature 2x and pressure 16x.
        if (!writeRegister(0x75, 0x00)) return false;  // IIR filter off.
        if (!writeRegister(0x5A, calculateHeaterResistance(kHeaterTemperatureC, kAmbientTemperatureC))) return false;
        if (!writeRegister(0x64, 0x64)) return false;  // Heater duration 150 ms.
        if (!writeRegister(0x71, 0x20)) return false;  // Variant 1 run_gas, nb_conv = 0.
        if (!writeRegister(0x74, 0x55)) return false;  // Forced mode.
        vTaskDelay(pdMS_TO_TICKS(200));
        return true;
    }

    float calculateTemperature(uint32_t temperatureAdc)
    {
        const float var1 = (((static_cast<float>(temperatureAdc) / 16384.0f) - (static_cast<float>(parT1_) / 1024.0f)) *
                            static_cast<float>(parT2_));
        const float centered =
            (static_cast<float>(temperatureAdc) / 131072.0f) - (static_cast<float>(parT1_) / 8192.0f);
        const float var2 = centered * centered * (static_cast<float>(parT3_) * 16.0f);
        tFine_           = var1 + var2;
        return tFine_ / 5120.0f;
    }

    float calculatePressure(uint32_t pressureAdc) const
    {
        float var1 = (tFine_ / 2.0f) - 64000.0f;
        float var2 = var1 * var1 * (static_cast<float>(parP6_) / 131072.0f);
        var2 += var1 * static_cast<float>(parP5_) * 2.0f;
        var2 = (var2 / 4.0f) + (static_cast<float>(parP4_) * 65536.0f);
        var1 =
            ((static_cast<float>(parP3_) * var1 * var1 / 16384.0f) + (static_cast<float>(parP2_) * var1)) / 524288.0f;
        var1 = (1.0f + (var1 / 32768.0f)) * static_cast<float>(parP1_);

        float pressure = 1048576.0f - static_cast<float>(pressureAdc);
        if (static_cast<int>(var1) != 0) {
            pressure         = ((pressure - (var2 / 4096.0f)) * 6250.0f) / var1;
            var1             = (static_cast<float>(parP9_) * pressure * pressure) / 2147483648.0f;
            var2             = pressure * (static_cast<float>(parP8_) / 32768.0f);
            const float var3 = (pressure / 256.0f) * (pressure / 256.0f) * (pressure / 256.0f) *
                               (static_cast<float>(parP10_) / 131072.0f);
            pressure += (var1 + var2 + var3 + (static_cast<float>(parP7_) * 128.0f)) / 16.0f;
        } else {
            pressure = 0;
        }
        return pressure;
    }

    float calculateHumidity(uint16_t humidityAdc) const
    {
        const float temperature = tFine_ / 5120.0f;
        const float var1        = static_cast<float>(humidityAdc) -
                           ((static_cast<float>(parH1_) * 16.0f) + ((static_cast<float>(parH3_) / 2.0f) * temperature));
        const float var2 = var1 * ((static_cast<float>(parH2_) / 262144.0f) *
                                   (1.0f + ((static_cast<float>(parH4_) / 16384.0f) * temperature) +
                                    ((static_cast<float>(parH5_) / 1048576.0f) * temperature * temperature)));
        const float var3 = static_cast<float>(parH6_) / 16384.0f;
        const float var4 = static_cast<float>(parH7_) / 2097152.0f;
        return std::clamp(var2 + ((var3 + (var4 * temperature)) * var2 * var2), 0.0f, 100.0f);
    }

    static float calculateGasResistanceHigh(uint16_t gasAdc, uint8_t gasRange)
    {
        const uint32_t var1 = static_cast<uint32_t>(262144) >> gasRange;
        int32_t var2        = static_cast<int32_t>(gasAdc) - 512;
        var2 *= 3;
        var2 = 4096 + var2;
        return 1000000.0f * static_cast<float>(var1) / static_cast<float>(var2);
    }

    uint8_t calculateHeaterResistance(uint16_t temperature, uint16_t ambientTemperature) const
    {
        if (temperature > 400) temperature = 400;
        const float var1 = (static_cast<float>(parGh1_) / 16.0f) + 49.0f;
        const float var2 = ((static_cast<float>(parGh2_) / 32768.0f) * 0.0005f) + 0.00235f;
        const float var3 = static_cast<float>(parGh3_) / 1024.0f;
        const float var4 = var1 * (1.0f + (var2 * static_cast<float>(temperature)));
        const float var5 = var4 + (var3 * static_cast<float>(ambientTemperature));
        return static_cast<uint8_t>(3.4f * ((var5 * (4.0f / (4.0f + static_cast<float>(resHeatRange_))) *
                                             (1.0f / (1.0f + (static_cast<float>(resHeatVal_) * 0.002f)))) -
                                            25.0f));
    }

    uint8_t address_;
    bool ready_     = false;
    uint16_t parT1_ = 0;
    int16_t parT2_  = 0;
    int8_t parT3_   = 0;
    uint16_t parP1_ = 0;
    int16_t parP2_ = 0, parP4_ = 0, parP5_ = 0, parP8_ = 0, parP9_ = 0;
    int8_t parP3_ = 0, parP6_ = 0, parP7_ = 0;
    uint8_t parP10_ = 0;
    uint16_t parH1_ = 0, parH2_ = 0;
    int8_t parH3_ = 0, parH4_ = 0, parH5_ = 0, parH7_ = 0;
    uint8_t parH6_ = 0;
    int8_t parGh1_ = 0, parGh3_ = 0;
    int16_t parGh2_       = 0;
    uint8_t resHeatRange_ = 0;
    int8_t resHeatVal_    = 0;
    int8_t rangeSwErr_    = 0;
    float tFine_          = 0;
};

class Bh1750Driver : public I2cDriver {
public:
    explicit Bh1750Driver(std::unique_ptr<I2cLink> link, bool systemBus) : I2cDriver(std::move(link), systemBus)
    {
        const uint8_t power = 0x01;
        const uint8_t mode  = 0x10;
        if (this->link()->write(0x23, &power, 1) != ESP_OK) address_ = 0x5C;
        const uint8_t selected = address_;
        this->link()->write(selected, &power, 1);
        this->link()->write(selected, &mode, 1);
    }
    Json metrics() override
    {
        uint8_t data[2] = {};
        Json json       = Json::object();
        if (link()->writeRead(address_, nullptr, 0, data, 2) != ESP_OK) return noResponse(address_);
        json["lux"] = Json::number(((data[0] << 8) | data[1]) / 1.2);
        return json;
    }
    uint8_t address_ = 0x23;
};

class Scd40Driver : public I2cDriver {
public:
    explicit Scd40Driver(std::unique_ptr<I2cLink> link, bool systemBus) : I2cDriver(std::move(link), systemBus)
    {
        const uint8_t start[2] = {0x21, 0xB1};
        this->link()->write(0x62, start, 2);
    }
    Json metrics() override
    {
        const uint8_t command[2] = {0xEC, 0x05};
        vTaskDelay(pdMS_TO_TICKS(5));
        uint8_t data[9] = {};
        Json json       = Json::object();
        if (link()->writeRead(0x62, command, 2, data, 9) != ESP_OK) return noResponse(0x62);
        if (sensirionCrc(data, 2) != data[2]) {
            json["error"] = Json::string("SCD40 数据校验失败或尚无新样本");
            return json;
        }
        const int co2         = (data[0] << 8) | data[1];
        const int rawT        = (data[3] << 8) | data[4];
        const int rawH        = (data[6] << 8) | data[7];
        json["co2_ppm"]       = Json::number(co2);
        json["temperature_c"] = Json::number(-45.0 + 175.0 * rawT / 65535.0);
        json["humidity"]      = Json::number(100.0 * rawH / 65535.0);
        return json;
    }
};

class Sgp30Driver : public I2cDriver {
public:
    explicit Sgp30Driver(std::unique_ptr<I2cLink> link, bool systemBus) : I2cDriver(std::move(link), systemBus)
    {
        const uint8_t init[2] = {0x20, 0x03};
        this->link()->write(0x58, init, 2);
    }
    Json metrics() override
    {
        const uint8_t command[2] = {0x20, 0x08};
        link()->write(0x58, command, 2);
        vTaskDelay(pdMS_TO_TICKS(15));
        uint8_t data[6] = {};
        Json json       = Json::object();
        if (link()->writeRead(0x58, nullptr, 0, data, 6) != ESP_OK) return noResponse(0x58);
        json["eco2_ppm"] = Json::number((data[0] << 8) | data[1]);
        json["tvoc_ppb"] = Json::number((data[3] << 8) | data[4]);
        return json;
    }
};

class Angle8Driver : public I2cDriver {
public:
    using I2cDriver::I2cDriver;
    Json metrics() override
    {
        const uint8_t reg    = 0x00;
        uint8_t analog[16]   = {};
        const uint8_t swReg  = 0x20;
        uint8_t sw           = 0;
        const uint8_t verReg = 0xFE;
        uint8_t version      = 0;
        Json json            = Json::object();
        if (link()->writeRead(0x43, &reg, 1, analog, sizeof(analog)) != ESP_OK) return noResponse(0x43);
        link()->writeRead(0x43, &swReg, 1, &sw, 1);
        link()->writeRead(0x43, &verReg, 1, &version, 1);
        Json angles = Json::array();
        for (int i = 0; i < 8; ++i) {
            const int raw = analog[i * 2] | (analog[i * 2 + 1] << 8);
            angles.push(Json::number(raw * 360.0 / 4095.0));
        }
        json["angle"]  = std::move(angles);
        json["switch"] = Json::number(sw);
        json["fw"]     = Json::number(version);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString();
        if (name != "rgb" && name != "rgb_all") return I2cDriver::action(request, response, error);
        const int bright = std::clamp(request["bright"].asInt(100), 0, 100);
        if (name == "rgb_all") {
            for (int i = 0; i < 9; ++i) {
                const uint8_t bytes[5] = {static_cast<uint8_t>(0x30 + i * 4),
                                          static_cast<uint8_t>(request["r"].asInt()),
                                          static_cast<uint8_t>(request["g"].asInt()),
                                          static_cast<uint8_t>(request["b"].asInt()), static_cast<uint8_t>(bright)};
                const esp_err_t err    = link()->write(0x43, bytes, sizeof(bytes));
                if (err != ESP_OK) {
                    error = "8Angle 灯效写入失败";
                    return err;
                }
            }
        } else {
            const int index = request["index"].asInt(0);
            if (index < 0 || index > 8) {
                error = "灯号超出 0-8";
                return ESP_ERR_INVALID_ARG;
            }
            const uint8_t bytes[5] = {static_cast<uint8_t>(0x30 + index * 4),
                                      static_cast<uint8_t>(request["r"].asInt()),
                                      static_cast<uint8_t>(request["g"].asInt()),
                                      static_cast<uint8_t>(request["b"].asInt()), static_cast<uint8_t>(bright)};
            const esp_err_t err    = link()->write(0x43, bytes, sizeof(bytes));
            if (err != ESP_OK) {
                error = "8Angle 灯效写入失败";
                return err;
            }
        }
        response = metrics();
        return response.find("error") ? ESP_FAIL : ESP_OK;
    }
};

class Encoder8Driver : public I2cDriver {
public:
    using I2cDriver::I2cDriver;
    Json metrics() override
    {
        const uint8_t reg       = 0x00;
        uint8_t counts[32]      = {};
        const uint8_t buttonReg = 0x50;
        uint8_t buttons[8]      = {};
        const uint8_t switchReg = 0x60;
        uint8_t sw              = 0;
        const uint8_t verReg    = 0xFE;
        uint8_t version         = 0;
        Json json               = Json::object();
        if (link()->writeRead(0x41, &reg, 1, counts, sizeof(counts)) != ESP_OK) return noResponse(0x41);
        link()->writeRead(0x41, &buttonReg, 1, buttons, sizeof(buttons));
        link()->writeRead(0x41, &switchReg, 1, &sw, 1);
        link()->writeRead(0x41, &verReg, 1, &version, 1);
        Json values = Json::array();
        for (int i = 0; i < 8; ++i) {
            const int32_t value = static_cast<int32_t>(counts[i * 4] | (counts[i * 4 + 1] << 8) |
                                                       (counts[i * 4 + 2] << 16) | (counts[i * 4 + 3] << 24));
            values.push(Json::number(value));
        }
        Json buttonBits = Json::array();
        for (uint8_t value : buttons) buttonBits.push(Json::number(value));
        json["count"]  = std::move(values);
        json["button"] = std::move(buttonBits);
        json["switch"] = Json::number(sw);
        json["fw"]     = Json::number(version);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString();
        if (name != "reset" && name != "reset_all" && name != "rgb") {
            return I2cDriver::action(request, response, error);
        }
        if (name == "reset_all") {
            for (int i = 0; i < 8; ++i) {
                const uint8_t bytes[2] = {static_cast<uint8_t>(0x40 + i), 1};
                const esp_err_t err    = link()->write(0x41, bytes, sizeof(bytes));
                if (err != ESP_OK) {
                    error = "8Encoder 写入失败";
                    return err;
                }
            }
        } else if (name == "reset") {
            const int index = request["index"].asInt(0);
            if (index < 0 || index > 7) {
                error = "编码器通道超出 0-7";
                return ESP_ERR_INVALID_ARG;
            }
            const uint8_t bytes[2] = {static_cast<uint8_t>(0x40 + index), 1};
            const esp_err_t err    = link()->write(0x41, bytes, sizeof(bytes));
            if (err != ESP_OK) {
                error = "8Encoder 写入失败";
                return err;
            }
        } else {
            const int index = request["index"].asInt(0);
            if (index < 0 || index > 8) {
                error = "灯号超出 0-8";
                return ESP_ERR_INVALID_ARG;
            }
            const uint8_t bytes[4] = {
                static_cast<uint8_t>(0x70 + index * 3), static_cast<uint8_t>(request["r"].asInt()),
                static_cast<uint8_t>(request["g"].asInt()), static_cast<uint8_t>(request["b"].asInt())};
            const esp_err_t err = link()->write(0x41, bytes, sizeof(bytes));
            if (err != ESP_OK) {
                error = "8Encoder 写入失败";
                return err;
            }
        }
        response = metrics();
        return response.find("error") ? ESP_FAIL : ESP_OK;
    }
};

class Relay4Driver : public I2cDriver {
public:
    Relay4Driver(std::unique_ptr<I2cLink> link, bool systemBus, const Json& settings)
        : I2cDriver(std::move(link), systemBus)
    {
        const uint8_t mode[2] = {0x10, 0x01};
        this->link()->write(0x26, mode, 2);
        if (settings.find("relay") != nullptr) {
            const uint8_t bytes[2] = {0x11, static_cast<uint8_t>(settings["relay"].asInt(0) & 0x0F)};
            this->link()->write(0x26, bytes, 2);
        }
    }
    Json metrics() override
    {
        const uint8_t reg = 0x11;
        uint8_t value     = 0;
        Json json         = Json::object();
        if (link()->writeRead(0x26, &reg, 1, &value, 1) != ESP_OK) return noResponse(0x26);
        json["relay"] = Json::number(value & 0x0F);
        Json relays   = Json::array();
        for (int i = 0; i < 4; ++i) relays.push(Json::number((value >> i) & 1));
        json["relays"] = std::move(relays);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString("relay");
        if (name != "relay" && name != "toggle" && name != "set") {
            return I2cDriver::action(request, response, error);
        }
        uint8_t current   = 0;
        const uint8_t reg = 0x11;
        if (link()->writeRead(0x26, &reg, 1, &current, 1) != ESP_OK) {
            response = noResponse(0x26);
            error    = response["error"].asString();
            return ESP_FAIL;
        }
        uint8_t next = current;
        if (name == "relay") {
            if (request.find("relay") == nullptr) {
                error = "缺少 relay 掩码";
                return ESP_ERR_INVALID_ARG;
            }
            next = static_cast<uint8_t>((current & 0xF0) | (request["relay"].asInt(0) & 0x0F));
        } else {
            const int channel = request["channel"].asInt(-1);
            if (channel < 0 || channel > 3) {
                error = "继电器通道是 0-3";
                return ESP_ERR_INVALID_ARG;
            }
            const uint8_t mask = static_cast<uint8_t>(1U << channel);
            if (name == "toggle") {
                next = static_cast<uint8_t>(next ^ mask);
            } else {
                if (request.find("on") == nullptr) {
                    error = "缺少 on 参数";
                    return ESP_ERR_INVALID_ARG;
                }
                const bool on = request["on"].isBool() ? request["on"].asBool() : request["on"].asInt() != 0;
                next          = on ? static_cast<uint8_t>(next | mask) : static_cast<uint8_t>(next & ~mask);
            }
        }
        const uint8_t bytes[2] = {0x11, next};
        const esp_err_t err    = link()->write(0x26, bytes, 2);
        if (err != ESP_OK) {
            error = "4Relay 写入失败";
            return err;
        }
        response = metrics();
        return response.find("error") ? ESP_FAIL : ESP_OK;
    }
};

class PaHubDriver : public I2cDriver {
public:
    PaHubDriver(std::unique_ptr<I2cLink> link, bool systemBus, const Json& settings)
        : I2cDriver(std::move(link), systemBus)
    {
        if (settings.find("channel") != nullptr) {
            const int ch = settings["channel"].asInt(0);
            if (ch >= 0 && ch <= 5) {
                channel_           = ch;
                const uint8_t mask = static_cast<uint8_t>(1U << channel_);
                this->link()->write(0x70, &mask, 1);
            }
        }
    }
    Json metrics() override
    {
        Json json       = Json::object();
        json["channel"] = Json::number(channel_);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString("scan");
        if (request.find("channel") != nullptr) channel_ = request["channel"].asInt(channel_);
        if (channel_ < 0 || channel_ > 5) {
            error = "PaHub 通道是 0-5";
            return ESP_ERR_INVALID_ARG;
        }
        const uint8_t mask = static_cast<uint8_t>(1U << channel_);
        if (link()->write(0x70, &mask, 1) != ESP_OK) {
            Json diagnosis = noResponse(0x70);
            response       = diagnosis;
            error          = diagnosis["error"].asString();
            return ESP_FAIL;
        }
        if (name == "channel") {
            response = metrics();
            return ESP_OK;
        }
        return I2cDriver::action(request, response, error);
    }
    int channel_ = 0;
};

class Ads1115Driver : public I2cDriver {
public:
    Ads1115Driver(std::unique_ptr<I2cLink> link, bool systemBus, const Json& settings)
        : I2cDriver(std::move(link), systemBus)
    {
        if (settings.find("channel") != nullptr) {
            const int ch = settings["channel"].asInt(0);
            if (ch >= 0 && ch <= 3) mux_ = 4 + ch;
        }
        if (settings.find("gain") != nullptr) {
            gain_ = settings["gain"].asString(gain_);
        }
    }
    Json metrics() override
    {
        const int gainCode     = gainBits(gain_);
        const uint16_t config  = static_cast<uint16_t>(0x8000 | (mux_ << 12) | gainCode | 0x0100 | 0x0080 | 0x0003);
        const uint8_t bytes[3] = {0x01, static_cast<uint8_t>(config >> 8), static_cast<uint8_t>(config)};
        Json json              = Json::object();
        if (link()->write(0x48, bytes, 3) != ESP_OK) return noResponse(0x48);
        vTaskDelay(pdMS_TO_TICKS(12));
        const uint8_t reg = 0x00;
        uint8_t data[2]   = {};
        if (link()->writeRead(0x48, &reg, 1, data, 2) != ESP_OK) return noResponse(0x48);
        const int16_t raw = static_cast<int16_t>((data[0] << 8) | data[1]);
        json["raw"]       = Json::number(raw);
        json["voltage"]   = Json::number(raw * fullScale(gain_) / 32768.0);
        json["channel"]   = Json::number(mux_ - 4);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        if (request.find("channel") != nullptr) mux_ = 4 + request["channel"].asInt(0);
        if (request.find("gain") != nullptr) gain_ = request["gain"].asString(gain_);
        response = metrics();
        return response.find("error") ? ESP_FAIL : ESP_OK;
    }

private:
    static int gainBits(const std::string& gain)
    {
        if (gain == "2/3") return 0x0000;
        if (gain == "2") return 0x0400;
        if (gain == "4") return 0x0600;
        if (gain == "8") return 0x0800;
        if (gain == "16") return 0x0A00;
        return 0x0200;
    }
    static double fullScale(const std::string& gain)
    {
        if (gain == "2/3") return 6.144;
        if (gain == "2") return 2.048;
        if (gain == "4") return 1.024;
        if (gain == "8") return 0.512;
        if (gain == "16") return 0.256;
        return 4.096;
    }
    int mux_          = 4;
    std::string gain_ = "1";
};

class RtcDriver : public I2cDriver {
public:
    using I2cDriver::I2cDriver;
    Json metrics() override
    {
        const uint8_t reg = 0x02;
        uint8_t data[7]   = {};
        Json json         = Json::object();
        if (link()->writeRead(0x51, &reg, 1, data, 7) != ESP_OK) return noResponse(0x51);
        char text[32];
        std::snprintf(text, sizeof(text), "20%02x-%02x-%02xT%02x:%02x:%02x", data[6] & 0x7F, data[5] & 0x1F,
                      data[3] & 0x3F, data[2] & 0x3F, data[1] & 0x7F, data[0] & 0x7F);
        json["time"] = Json::string(text);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString();
        if (name != "time" && name != "sync") return I2cDriver::action(request, response, error);
        int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
        if (name == "sync") {
            const Json* epoch = request.find("epoch");
            if (epoch == nullptr || !epoch->isNumber() || epoch->asNumber() <= 0) {
                error = "epoch 必须是 Unix 秒";
                return ESP_ERR_INVALID_ARG;
            }
            const int tzMin = request["tz_min"].asInt(480);
            if (tzMin < -720 || tzMin > 840) {
                error = "tz_min 超出范围";
                return ESP_ERR_INVALID_ARG;
            }
            const time_t local = static_cast<time_t>(static_cast<int64_t>(epoch->asNumber()) + tzMin * 60);
            std::tm tm         = {};
            if (gmtime_r(&local, &tm) == nullptr) {
                error = "epoch 无法转换";
                return ESP_ERR_INVALID_ARG;
            }
            year   = tm.tm_year + 1900;
            month  = tm.tm_mon + 1;
            day    = tm.tm_mday;
            hour   = tm.tm_hour;
            minute = tm.tm_min;
            second = tm.tm_sec;
        } else if (std::sscanf(request["time"].asString().c_str(), "%d-%d-%dT%d:%d:%d", &year, &month, &day, &hour,
                               &minute, &second) != 6) {
            error = "时间格式应为 2026-11-18T10:00:00";
            return ESP_ERR_INVALID_ARG;
        }
        auto bcd               = [](int value) { return static_cast<uint8_t>(((value / 10) << 4) | (value % 10)); };
        const uint8_t bytes[8] = {0x02, bcd(second), bcd(minute), bcd(hour), bcd(day), 0, bcd(month), bcd(year % 100)};
        const esp_err_t err    = link()->write(0x51, bytes, 8);
        if (err == ESP_OK) response = metrics();
        return err;
    }
};

class CustomI2cDriver : public I2cDriver {
public:
    CustomI2cDriver(std::unique_ptr<I2cLink> link, bool systemBus, const Json& settings)
        : I2cDriver(std::move(link), systemBus)
    {
        loadSettings(settings);
        runInitUnlocked();
    }
    bool reconfigure(const Json& settings) override
    {
        std::lock_guard<std::mutex> lock(busMutex());
        loadSettings(settings);
        runInitUnlocked();
        return true;
    }
    Json metrics() override
    {
        Json json = I2cDriver::metrics();
        std::lock_guard<std::mutex> lock(busMutex());
        if (address_ < 1 || address_ > 126) {
            if (hasProto_) json["error"] = Json::string("未设置有效的 I2C 从机地址 (1–126)");
            return json;
        }
        if (reserved(systemBus(), static_cast<uint8_t>(address_))) {
            json["error"] = Json::string("该地址属于板载系统芯片保留地址");
            return json;
        }
        const Json* poll = protocol_.find("poll");
        if (poll == nullptr || !poll->isObject()) return json;
        const int readLen = std::clamp((*poll)["read_len"].asInt(0), 0, 64);
        std::vector<uint8_t> tx;
        std::string buildErr;
        if (!buildProtoPayload(*poll, Json::object(), tx, &buildErr)) {
            json["error"] = Json::string(buildErr);
            return json;
        }
        if (tx.empty() && readLen == 0) return json;
        const int waitMs = std::clamp((*poll)["wait_ms"].asInt(0), 0, 250);
        if (readLen == 0) {
            if (link()->write(static_cast<uint8_t>(address_), tx.data(), tx.size()) != ESP_OK) {
                Json diagnosis = noResponse(static_cast<uint8_t>(address_));
                json["error"]  = diagnosis["error"];
                json["found"]  = diagnosis["found"];
                if (const Json* s = diagnosis.find("suggest")) json["suggest"] = *s;
            }
            return json;
        }
        std::vector<uint8_t> rx(static_cast<size_t>(readLen));
        esp_err_t err = ESP_OK;
        if (waitMs > 0 && !tx.empty()) {
            err = link()->write(static_cast<uint8_t>(address_), tx.data(), tx.size());
            if (err == ESP_OK) {
                vTaskDelay(pdMS_TO_TICKS(waitMs));
                err = link()->writeRead(static_cast<uint8_t>(address_), nullptr, 0, rx.data(), rx.size());
            }
        } else {
            err = link()->writeRead(static_cast<uint8_t>(address_), tx.empty() ? nullptr : tx.data(), tx.size(),
                                    rx.data(), rx.size());
        }
        if (err != ESP_OK) {
            Json diagnosis = noResponse(static_cast<uint8_t>(address_));
            json["error"]  = diagnosis["error"];
            json["found"]  = diagnosis["found"];
            if (const Json* s = diagnosis.find("suggest")) json["suggest"] = *s;
            return json;
        }
        json["raw_hex"] = Json::string(toHex(rx.data(), rx.size()));
        evaluateProtoFields(protocol_, rx.data(), rx.size(), json);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString(request["name"].asString("scan"));
        if (name == "poll" || name == "sample") {
            response = metrics();
            return response.find("error") != nullptr ? ESP_FAIL : ESP_OK;
        }
        if (name == "init") {
            std::lock_guard<std::mutex> lock(busMutex());
            runInitUnlocked();
            response["initialized"] = Json::boolean(true);
            return ESP_OK;
        }
        {
            std::lock_guard<std::mutex> lock(busMutex());
            if (protocol_.find("actions") != nullptr && protocol_["actions"].isArray()) {
                for (const Json& act : protocol_["actions"].items()) {
                    if (act["name"].asString() != name) continue;
                    const int addr = parseProtoAddress(act["address"], address_);
                    if (addr < 1 || addr > 126) {
                        error = "I2C 地址无效";
                        return ESP_ERR_INVALID_ARG;
                    }
                    if (reserved(systemBus(), static_cast<uint8_t>(addr))) {
                        error = "该地址属于板载保留地址";
                        return ESP_ERR_INVALID_STATE;
                    }
                    std::vector<uint8_t> tx;
                    if (!buildProtoPayload(act, request, tx, &error)) return ESP_ERR_INVALID_ARG;
                    const int readLen = std::clamp(act["read_len"].asInt(0), 0, 64);
                    const int waitMs  = std::clamp(act["wait_ms"].asInt(0), 0, 250);
                    if (readLen == 0) {
                        const esp_err_t err = link()->write(static_cast<uint8_t>(addr), tx.data(), tx.size());
                        if (err != ESP_OK) {
                            error = noResponse(static_cast<uint8_t>(addr))["error"].asString();
                            return err;
                        }
                        response["tx_hex"] = Json::string(toHex(tx.data(), tx.size()));
                        return ESP_OK;
                    }
                    std::vector<uint8_t> rx(static_cast<size_t>(readLen));
                    esp_err_t err = ESP_OK;
                    if (waitMs > 0 && !tx.empty()) {
                        err = link()->write(static_cast<uint8_t>(addr), tx.data(), tx.size());
                        if (err == ESP_OK) {
                            vTaskDelay(pdMS_TO_TICKS(waitMs));
                            err = link()->writeRead(static_cast<uint8_t>(addr), nullptr, 0, rx.data(), rx.size());
                        }
                    } else {
                        err = link()->writeRead(static_cast<uint8_t>(addr), tx.empty() ? nullptr : tx.data(), tx.size(),
                                                rx.data(), rx.size());
                    }
                    if (err != ESP_OK) {
                        error = noResponse(static_cast<uint8_t>(addr))["error"].asString();
                        return err;
                    }
                    response["hex"] = Json::string(toHex(rx.data(), rx.size()));
                    evaluateProtoFields(protocol_, rx.data(), rx.size(), response);
                    return ESP_OK;
                }
            }
        }
        return I2cDriver::action(request, response, error);
    }

private:
    void loadSettings(const Json& settings)
    {
        if (settings.find("protocol") != nullptr && settings["protocol"].isObject()) {
            protocol_ = settings["protocol"];
            hasProto_ = true;
            address_  = parseProtoAddress(protocol_["address"], -1);
        } else {
            protocol_ = Json::object();
            hasProto_ = false;
            address_  = -1;
        }
    }
    void runInitUnlocked()
    {
        if (!hasProto_ || address_ < 1 || address_ > 126 || reserved(systemBus(), static_cast<uint8_t>(address_))) {
            return;
        }
        const Json* inits = protocol_.find("init_cmds");
        if (inits == nullptr || !inits->isArray()) return;
        for (const Json& cmd : inits->items()) {
            std::vector<uint8_t> tx;
            if (buildProtoPayload(cmd, Json::object(), tx, nullptr) && !tx.empty()) {
                link()->write(static_cast<uint8_t>(address_), tx.data(), tx.size());
                const int waitMs = std::clamp(cmd["wait_ms"].asInt(0), 0, 250);
                if (waitMs > 0) vTaskDelay(pdMS_TO_TICKS(waitMs));
            }
        }
    }

    bool hasProto_ = false;
    int address_   = -1;
    Json protocol_ = Json::object();
};

uint8_t firstPresent(I2cLink* link, std::initializer_list<uint8_t> addresses)
{
    const std::vector<uint8_t> found = link->scan();
    for (uint8_t address : addresses) {
        for (uint8_t item : found) {
            if (item == address) return address;
        }
    }
    return *addresses.begin();
}

}  // namespace

std::unique_ptr<PortDriver> makeI2cDriver(const std::string& device, std::unique_ptr<I2cLink> link, bool systemBus,
                                          const Json& settings)
{
    if (device == "i2c.custom" || (settings.find("protocol") != nullptr && settings["protocol"].isObject())) {
        return std::make_unique<CustomI2cDriver>(std::move(link), systemBus, settings);
    }
    if (device == "m5.unit.env3" || device == "m5.unit.sht30")
        return std::make_unique<Sht3xDriver>(std::move(link), systemBus);
    if (device == "m5.unit.sht4x") return std::make_unique<Sht4xDriver>(std::move(link), systemBus);
    if (device == "m5.unit.aht20") return std::make_unique<Aht20Driver>(std::move(link), systemBus);
    if (device == "m5.unit.spa06") {
        const uint8_t address = firstPresent(link.get(), {0x77, 0x76});
        return std::make_unique<Spa06Driver>(std::move(link), systemBus, address);
    }
    if (device == "m5.unit.envpro") {
        const uint8_t address = firstPresent(link.get(), {0x77, 0x76});
        return std::make_unique<Bme688Driver>(std::move(link), systemBus, address);
    }
    if (device == "m5.unit.bmp280") {
        const uint8_t address = firstPresent(link.get(), {0x76, 0x77});
        return std::make_unique<Bmp280Driver>(std::move(link), systemBus, address);
    }
    if (device == "m5.unit.env2") return std::make_unique<Sht3xDriver>(std::move(link), systemBus);
    if (device == "m5.unit.bh1750") return std::make_unique<Bh1750Driver>(std::move(link), systemBus);
    if (device == "m5.unit.scd40") return std::make_unique<Scd40Driver>(std::move(link), systemBus);
    if (device == "m5.unit.sgp30") return std::make_unique<Sgp30Driver>(std::move(link), systemBus);
    if (device == "m5.unit.8angle") return std::make_unique<Angle8Driver>(std::move(link), systemBus);
    if (device == "m5.unit.8encoder") return std::make_unique<Encoder8Driver>(std::move(link), systemBus);
    if (device == "m5.unit.4relay") return std::make_unique<Relay4Driver>(std::move(link), systemBus, settings);
    if (device == "m5.unit.pahub") return std::make_unique<PaHubDriver>(std::move(link), systemBus, settings);
    if (device == "m5.unit.ads1115") return std::make_unique<Ads1115Driver>(std::move(link), systemBus, settings);
    if (device == "m5.unit.bm8563") return std::make_unique<RtcDriver>(std::move(link), systemBus);
    return std::make_unique<I2cDriver>(std::move(link), systemBus);
}

}  // namespace hub
