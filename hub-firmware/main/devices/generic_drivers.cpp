#include "drivers.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>

#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hub/custom_proto.hpp"
#include "util.hpp"

namespace hub {
namespace {

class GpioDriver : public PortDriver {
public:
    GpioDriver(std::string device, gpio_num_t a, gpio_num_t b, bool input, const Json& settings)
        : device_(std::move(device)), a_(a), b_(b), input_(input)
    {
        pull_ = settings["pull"].asBool(true);

        gpio_config_t config = {};
        config.pin_bit_mask  = (1ULL << a_) | (1ULL << b_);
        config.mode          = input ? GPIO_MODE_INPUT : GPIO_MODE_INPUT_OUTPUT;
        config.pull_up_en    = (input && pull_) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
        config.pull_down_en  = GPIO_PULLDOWN_DISABLE;
        config.intr_type     = GPIO_INTR_DISABLE;
        gpio_config(&config);
        if (!input) applyOutputLevels(settings);
    }
    ~GpioDriver() override
    {
        gpio_reset_pin(a_);
        gpio_reset_pin(b_);
    }
    bool reconfigure(const Json& settings) override
    {
        if (input_) {
            pull_                           = settings["pull"].asBool(true);
            const gpio_pull_mode_t pullMode = pull_ ? GPIO_PULLUP_ONLY : GPIO_FLOATING;
            gpio_set_pull_mode(a_, pullMode);
            gpio_set_pull_mode(b_, pullMode);
        } else {
            applyOutputLevels(settings);
        }
        return true;
    }
    Json metrics() override
    {
        Json json       = Json::object();
        const int levA  = gpio_get_level(a_);
        const int levB  = gpio_get_level(b_);
        json["level_a"] = Json::number(levA);
        json["level_b"] = Json::number(levB);
        json["level"]   = Json::number(levA);
        json["pin"]     = Json::string("both");
        if (input_) json["pull"] = Json::boolean(pull_);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString(request["name"].asString("read"));
        if (name == "read" || name == "gpio_get") {
            response = metrics();
            return ESP_OK;
        }
        if (!input_ && (name == "write" || name == "level" || name == "gpio_set" || name == "toggle")) {
            const std::string target = request["pin"].asString();
            if (name == "toggle") {
                if (target == "a") {
                    gpio_set_level(a_, gpio_get_level(a_) ? 0 : 1);
                } else if (target == "b") {
                    gpio_set_level(b_, gpio_get_level(b_) ? 0 : 1);
                } else {
                    gpio_set_level(a_, gpio_get_level(a_) ? 0 : 1);
                    gpio_set_level(b_, gpio_get_level(b_) ? 0 : 1);
                }
                response = metrics();
                return ESP_OK;
            }
            const Json* valNode = request.find("value") != nullptr ? request.find("value") : request.find("level");
            const int level     = valNode != nullptr ? jsonLevel(*valNode, 0) : 0;
            if (request.find("level_a") != nullptr || request.find("level_b") != nullptr) {
                if (request.find("level_a") != nullptr) gpio_set_level(a_, jsonLevel(request["level_a"], level));
                if (request.find("level_b") != nullptr) gpio_set_level(b_, jsonLevel(request["level_b"], level));
            } else if (target == "a") {
                gpio_set_level(a_, level);
            } else if (target == "b") {
                gpio_set_level(b_, level);
            } else {
                gpio_set_level(a_, level);
                gpio_set_level(b_, level);
            }
            response = metrics();
            return ESP_OK;
        }
        error = "GPIO 不支持该操作";
        return ESP_ERR_NOT_SUPPORTED;
    }

private:
    static int jsonLevel(const Json& value, int fallback)
    {
        if (value.isBool()) return value.asBool() ? 1 : 0;
        if (value.isNumber()) return value.asInt() ? 1 : 0;
        return fallback;
    }
    void applyOutputLevels(const Json& settings)
    {
        const int fallback = jsonLevel(settings["level"], 0);
        const int levelA   = settings.find("level_a") != nullptr ? jsonLevel(settings["level_a"], fallback) : fallback;
        const int levelB   = settings.find("level_b") != nullptr ? jsonLevel(settings["level_b"], fallback) : fallback;
        gpio_set_level(a_, levelA);
        gpio_set_level(b_, levelB);
    }

    std::string device_;
    gpio_num_t a_;
    gpio_num_t b_;
    bool input_;
    bool pull_ = true;
};

adc_oneshot_unit_handle_t adcUnit(adc_unit_t unit)
{
    static adc_oneshot_unit_handle_t handles[2] = {};
    const int index                             = unit == ADC_UNIT_2 ? 1 : 0;
    if (handles[index] == nullptr) {
        adc_oneshot_unit_init_cfg_t config = {};
        config.unit_id                     = unit;
        if (adc_oneshot_new_unit(&config, &handles[index]) != ESP_OK) return nullptr;
    }
    return handles[index];
}

class AdcDriver : public PortDriver {
public:
    AdcDriver(gpio_num_t pinA, gpio_num_t pinB, const Json& settings) : pinA_(pinA), pinB_(pinB)
    {
        if (adc_oneshot_io_to_channel(pinA_, &unit_, &channel_) == ESP_OK) {
            handle_ = adcUnit(unit_);
            if (handle_ != nullptr) {
                adc_oneshot_chan_cfg_t config = {};
                config.atten                  = ADC_ATTEN_DB_12;
                config.bitwidth               = ADC_BITWIDTH_DEFAULT;
                ready_                        = adc_oneshot_config_channel(handle_, channel_, &config) == ESP_OK;
            }
        }
        pullB_             = settings["pull"].asBool(true);
        gpio_config_t bCfg = {};
        bCfg.pin_bit_mask  = 1ULL << pinB_;
        bCfg.mode          = GPIO_MODE_INPUT;
        bCfg.pull_up_en    = pullB_ ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
        bCfg.pull_down_en  = GPIO_PULLDOWN_DISABLE;
        bCfg.intr_type     = GPIO_INTR_DISABLE;
        gpio_config(&bCfg);
    }
    ~AdcDriver() override
    {
        gpio_reset_pin(pinB_);
    }
    bool reconfigure(const Json& settings) override
    {
        pullB_ = settings["pull"].asBool(true);
        gpio_set_pull_mode(pinB_, pullB_ ? GPIO_PULLUP_ONLY : GPIO_FLOATING);
        return true;
    }
    Json metrics() override
    {
        Json json       = Json::object();
        int raw         = 0;
        json["level_b"] = Json::number(gpio_get_level(pinB_));
        if (!ready_) {
            json["error"] = Json::string("该端口不支持硬件 ADC（仅 PORT.0–9 的 A 脚支持 ADC）");
        } else if (adc_oneshot_read(handle_, channel_, &raw) == ESP_OK) {
            json["raw"]     = Json::number(raw);
            json["voltage"] = Json::number(std::round((raw * 3.3 / 4095.0) * 1000.0) / 1000.0);
        } else {
            json["error"] = Json::string("ADC 读取失败");
        }
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString(request["name"].asString("read"));
        if (name == "read" || name == "sample") {
            response = metrics();
            return ESP_OK;
        }
        error = "ADC 仅支持 read 操作";
        return ESP_ERR_NOT_SUPPORTED;
    }

private:
    gpio_num_t pinA_;
    gpio_num_t pinB_;
    bool pullB_                       = true;
    adc_unit_t unit_                  = ADC_UNIT_1;
    adc_channel_t channel_            = ADC_CHANNEL_0;
    adc_oneshot_unit_handle_t handle_ = nullptr;
    bool ready_                       = false;
};

class PwmDriver : public PortDriver {
public:
    PwmDriver(gpio_num_t pin, std::string pinName, int channel, int timer, int frequency, int duty, bool servo,
              int angle)
        : pin_(pin),
          pinName_(std::move(pinName)),
          channel_(static_cast<ledc_channel_t>(channel)),
          timer_(static_cast<ledc_timer_t>(timer >= 0 && timer < 4 ? timer : (channel % 4))),
          servo_(servo),
          angle_(std::clamp(angle, 0, 180)),
          duty_(std::clamp(duty, 0, 100)),
          frequency_(servo ? 50 : std::max(1, frequency))
    {
        configure(frequency_, servo_ ? angleToDuty(angle_) : percentToDuty(duty_));
    }
    ~PwmDriver() override
    {
        ledc_stop(LEDC_LOW_SPEED_MODE, channel_, 0);
        gpio_reset_pin(pin_);
    }
    bool reconfigure(const Json& settings) override
    {
        if (servo_) {
            angle_ = std::clamp(settings["angle"].asInt(angle_), 0, 180);
            ledc_set_duty(LEDC_LOW_SPEED_MODE, channel_, angleToDuty(angle_));
            ledc_update_duty(LEDC_LOW_SPEED_MODE, channel_);
            return true;
        }
        // LEDC timers can be shared by several ports. A frequency change must
        // rebuild the resource plan instead of retuning a shared timer here.
        duty_ = std::clamp(settings["duty"].asInt(duty_), 0, 100);
        ledc_set_duty(LEDC_LOW_SPEED_MODE, channel_, percentToDuty(duty_));
        ledc_update_duty(LEDC_LOW_SPEED_MODE, channel_);
        return true;
    }
    Json metrics() override
    {
        Json json    = Json::object();
        json["freq"] = Json::number(frequency_);
        json["pin"]  = Json::string(pinName_);
        json["gpio"] = Json::number(static_cast<int>(pin_));
        if (servo_)
            json["angle"] = Json::number(angle_);
        else
            json["duty"] = Json::number(duty_);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        const std::string name = request["action"].asString(request["name"].asString("set"));
        if (servo_ && (name == "angle" || name == "set")) {
            angle_ = std::clamp(request["value"].asInt(request["angle"].asInt(angle_)), 0, 180);
            ledc_set_duty(LEDC_LOW_SPEED_MODE, channel_, angleToDuty(angle_));
            ledc_update_duty(LEDC_LOW_SPEED_MODE, channel_);
            response = metrics();
            return ESP_OK;
        }
        if (!servo_ && (name == "duty" || name == "set" || name == "freq")) {
            const int requestedFreq = request["freq"].asInt(request["frequency"].asInt(frequency_));
            if (requestedFreq != frequency_) {
                error = "PWM 频率变更请更新端口设置，以重新分配 LEDC 定时器";
                return ESP_ERR_INVALID_STATE;
            }
            if (request.find("duty") != nullptr || request.find("value") != nullptr) {
                duty_ = std::clamp(request["duty"].asInt(request["value"].asInt(duty_)), 0, 100);
                ledc_set_duty(LEDC_LOW_SPEED_MODE, channel_, percentToDuty(duty_));
                ledc_update_duty(LEDC_LOW_SPEED_MODE, channel_);
            }
            response = metrics();
            return ESP_OK;
        }
        error = "PWM 不支持该操作";
        return ESP_ERR_NOT_SUPPORTED;
    }

private:
    static uint32_t percentToDuty(int percent)
    {
        return static_cast<uint32_t>(percent) * 16383 / 100;
    }
    static uint32_t angleToDuty(int angle)
    {
        const int pulse = 500 + angle * 2000 / 180;
        return static_cast<uint32_t>(pulse) * 16384 / 20000;
    }
    void configure(int frequency, uint32_t duty)
    {
        if (frequency < 1) frequency = 1;
        ledc_timer_config_t timer = {};
        timer.speed_mode          = LEDC_LOW_SPEED_MODE;
        timer.timer_num           = timer_;
        timer.duty_resolution     = LEDC_TIMER_14_BIT;
        timer.freq_hz             = frequency;
        timer.clk_cfg             = LEDC_AUTO_CLK;
        ledc_timer_config(&timer);
        ledc_channel_config_t channel = {};
        channel.gpio_num              = pin_;
        channel.speed_mode            = LEDC_LOW_SPEED_MODE;
        channel.channel               = channel_;
        channel.timer_sel             = timer_;
        channel.duty                  = duty;
        channel.hpoint                = 0;
        ledc_channel_config(&channel);
        frequency_ = frequency;
    }
    gpio_num_t pin_;
    std::string pinName_;
    ledc_channel_t channel_;
    ledc_timer_t timer_;
    bool servo_;
    int angle_;
    int duty_;
    int frequency_;
};

class UartDriver : public PortDriver {
public:
    UartDriver(std::string device, uart_port_t uart, gpio_num_t tx, gpio_num_t rx, const Json& settings)
        : device_(std::move(device)), uart_(uart), baud_(settings["baud"].asInt(115200))
    {
        uart_config_t config = {};
        config.baud_rate     = baud_ > 0 ? baud_ : 115200;
        config.data_bits     = UART_DATA_8_BITS;
        config.parity        = UART_PARITY_DISABLE;
        config.stop_bits     = UART_STOP_BITS_1;
        config.flow_ctrl     = UART_HW_FLOWCTRL_DISABLE;
        config.source_clk    = UART_SCLK_DEFAULT;
        ready_               = uart_driver_install(uart_, 1024, 0, 0, nullptr, 0) == ESP_OK &&
                 uart_param_config(uart_, &config) == ESP_OK &&
                 uart_set_pin(uart_, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK;
        loadProtocol(settings);
        runInitCommands();
    }
    ~UartDriver() override
    {
        if (ready_) uart_driver_delete(uart_);
    }
    bool reconfigure(const Json& settings) override
    {
        const int nextBaud = settings["baud"].asInt(115200);
        if (nextBaud != baud_) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        loadProtocol(settings);
        runInitCommandsUnlocked();
        return true;
    }
    Json metrics() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Json json     = Json::object();
        json["ready"] = Json::boolean(ready_);
        json["baud"]  = Json::number(baud_);
        if (!ready_) return json;

        if (hasProto_ && protocol_.find("poll") != nullptr && protocol_["poll"].isObject()) {
            const Json& poll = protocol_["poll"];
            std::vector<uint8_t> txBytes;
            buildProtoPayload(poll, Json::object(), txBytes, nullptr);
            if (!txBytes.empty()) {
                uart_flush_input(uart_);
                uart_write_bytes(uart_, txBytes.data(), txBytes.size());
            }
            const int waitMs  = std::clamp(poll["wait_ms"].asInt(txBytes.empty() ? 0 : 40), 0, 500);
            const int readLen = std::clamp(poll["read_len"].asInt(64), 1, 256);
            std::vector<uint8_t> buf(static_cast<size_t>(readLen));
            const int count = uart_read_bytes(uart_, buf.data(), buf.size(), pdMS_TO_TICKS(std::max(waitMs, 5)));
            if (count > 0) {
                lastFrame_.assign(buf.begin(), buf.begin() + count);
                rx_ = toHex(buf.data(), static_cast<size_t>(count));
            }
            if (!lastFrame_.empty()) {
                evaluateProtoFields(protocol_, lastFrame_.data(), lastFrame_.size(), json);
            }
            json["rx"] = Json::string(rx_);
            return json;
        }

        uint8_t buffer[128];
        const int count = uart_read_bytes(uart_, buffer, sizeof(buffer), 0);
        if (count > 0) {
            lastFrame_.assign(buffer, buffer + count);
            rx_ += toHex(buffer, static_cast<size_t>(count));
            if (rx_.size() > 256) rx_.erase(0, rx_.size() - 256);
        }
        if (hasProto_ && !lastFrame_.empty()) {
            evaluateProtoFields(protocol_, lastFrame_.data(), lastFrame_.size(), json);
        }
        json["rx"] = Json::string(rx_);
        return json;
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready_) {
            error = "UART 未就绪";
            return ESP_FAIL;
        }
        const std::string name = request["action"].asString(request["name"].asString("write"));
        if (name == "read" || name == "poll") {
            // Release lock? Call unlocked helper:
            response["rx"] = Json::string(rx_);
            if (hasProto_ && !lastFrame_.empty()) {
                evaluateProtoFields(protocol_, lastFrame_.data(), lastFrame_.size(), response);
            }
            return ESP_OK;
        }
        if (name == "clear") {
            rx_.clear();
            lastFrame_.clear();
            uart_flush_input(uart_);
            response["rx"] = Json::string("");
            return ESP_OK;
        }
        if (hasProto_ && protocol_.find("actions") != nullptr && protocol_["actions"].isArray()) {
            for (const Json& act : protocol_["actions"].items()) {
                if (act["name"].asString() == name) {
                    std::vector<uint8_t> txBytes;
                    if (!buildProtoPayload(act, request, txBytes, &error)) return ESP_ERR_INVALID_ARG;
                    if (!txBytes.empty()) {
                        uart_flush_input(uart_);
                        uart_write_bytes(uart_, txBytes.data(), txBytes.size());
                    }
                    response["written"] = Json::number(static_cast<int>(txBytes.size()));
                    response["tx_hex"]  = Json::string(toHex(txBytes.data(), txBytes.size()));
                    const int readLen   = std::clamp(act["read_len"].asInt(0), 0, 256);
                    const int waitMs    = std::clamp(act["wait_ms"].asInt(40), 0, 500);
                    if (readLen > 0) {
                        std::vector<uint8_t> rxBuf(static_cast<size_t>(readLen));
                        const int got =
                            uart_read_bytes(uart_, rxBuf.data(), rxBuf.size(), pdMS_TO_TICKS(std::max(waitMs, 5)));
                        if (got > 0) {
                            lastFrame_.assign(rxBuf.begin(), rxBuf.begin() + got);
                            rx_                = toHex(rxBuf.data(), static_cast<size_t>(got));
                            response["rx_hex"] = Json::string(rx_);
                            evaluateProtoFields(protocol_, lastFrame_.data(), lastFrame_.size(), response);
                        }
                    }
                    return ESP_OK;
                }
            }
        }
        if (name != "write" && name != "send") {
            error = "UART 不支持该操作: " + name;
            return ESP_ERR_NOT_SUPPORTED;
        }
        std::vector<uint8_t> bytes;
        if (request.find("hex") != nullptr) {
            if (!parseProtoHex(request["hex"].asString(), bytes)) {
                error = "hex 格式不正确";
                return ESP_ERR_INVALID_ARG;
            }
        } else if (const Json* data = request.find("data"); data != nullptr && data->isArray()) {
            for (const Json& item : data->items()) bytes.push_back(static_cast<uint8_t>(item.asInt()));
        } else {
            const std::string text = request["text"].asString();
            bytes.assign(text.begin(), text.end());
        }
        appendProtoChecksum(request["append_crc"].asString(), bytes);
        uart_write_bytes(uart_, bytes.data(), bytes.size());
        response["written"] = Json::number(static_cast<int>(bytes.size()));
        const int readLen   = std::clamp(request["read_len"].asInt(0), 0, 256);
        if (readLen > 0) {
            const int waitMs = std::clamp(request["wait_ms"].asInt(50), 5, 500);
            std::vector<uint8_t> rxBuf(static_cast<size_t>(readLen));
            const int got = uart_read_bytes(uart_, rxBuf.data(), rxBuf.size(), pdMS_TO_TICKS(waitMs));
            if (got > 0) response["rx_hex"] = Json::string(toHex(rxBuf.data(), static_cast<size_t>(got)));
        }
        return ESP_OK;
    }

private:
    void loadProtocol(const Json& settings)
    {
        if (settings.find("protocol") != nullptr && settings["protocol"].isObject()) {
            protocol_ = settings["protocol"];
            hasProto_ = true;
        } else {
            protocol_ = Json::object();
            hasProto_ = (device_ == "uart.custom");
        }
    }
    void runInitCommands()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        runInitCommandsUnlocked();
    }
    void runInitCommandsUnlocked()
    {
        if (!ready_ || !hasProto_) return;
        const Json* inits = protocol_.find("init_cmds");
        if (inits == nullptr || !inits->isArray()) return;
        for (const Json& cmd : inits->items()) {
            std::vector<uint8_t> bytes;
            if (buildProtoPayload(cmd, Json::object(), bytes, nullptr) && !bytes.empty()) {
                uart_write_bytes(uart_, bytes.data(), bytes.size());
                const int waitMs = std::clamp(cmd["wait_ms"].asInt(0), 0, 250);
                if (waitMs > 0) vTaskDelay(pdMS_TO_TICKS(waitMs));
            }
        }
    }

    std::mutex mutex_;
    std::string device_;
    uart_port_t uart_;
    int baud_      = 115200;
    bool ready_    = false;
    bool hasProto_ = false;
    Json protocol_ = Json::object();
    std::string rx_;
    std::vector<uint8_t> lastFrame_;
};

}  // namespace

std::unique_ptr<PortDriver> makeGpioDriver(const std::string& device, gpio_num_t a, gpio_num_t b, bool input,
                                           const Json& settings)
{
    return std::make_unique<GpioDriver>(device, a, b, input, settings);
}

std::unique_ptr<PortDriver> makeAdcDriver(gpio_num_t pinA, gpio_num_t pinB, const Json& settings)
{
    return std::make_unique<AdcDriver>(pinA, pinB, settings);
}

std::unique_ptr<PortDriver> makePwmDriver(gpio_num_t pin, const std::string& pinName, int channel, int timer,
                                          int frequency, int duty, bool servo, int angle)
{
    return std::make_unique<PwmDriver>(pin, pinName, channel, timer, frequency, duty, servo, angle);
}

std::unique_ptr<PortDriver> makeUartDriver(const std::string& device, uart_port_t uart, gpio_num_t tx, gpio_num_t rx,
                                           const Json& settings)
{
    return std::make_unique<UartDriver>(device, uart, tx, rx, settings);
}

}  // namespace hub
