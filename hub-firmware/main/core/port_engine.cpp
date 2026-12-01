#include "port_engine.hpp"

#include <array>
#include <cstdint>
#include <cstdio>

#include "board/pinmap.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "hub/device_catalog.hpp"
#include "hub/resource_plan.hpp"

namespace hub {
namespace {
constexpr const char* TAG                = "ports";
constexpr uint32_t kFastPollMs           = 50;
constexpr uint32_t kSlowPollMs           = 500;
constexpr uint32_t kSlowSchedulerTickMs  = 100;
constexpr uint32_t kFailureBackoffMs     = 2000;
constexpr uint32_t kPublishMinIntervalMs = 100;
constexpr uint8_t kFailuresBeforeBackoff = 3;
constexpr uint32_t kFastTaskStack        = 4096;
constexpr uint32_t kSlowTaskStack        = 6144;
constexpr UBaseType_t kFastTaskPriority  = 4;
constexpr UBaseType_t kSlowTaskPriority  = 2;

bool isFastPollMode(const std::string& mode)
{
    return mode == "gpio_in" || mode == "gpio_out" || mode == "adc" || mode == "pwm" || mode == "servo";
}

bool isSlowPollMode(const std::string& mode)
{
    return mode == "chain" || mode == "i2c" || mode == "uart" || mode == "rgb";
}

bool metricsFailed(const Json& metrics)
{
    if (!metrics.isObject()) return true;
    if (const Json* error = metrics.find("error");
        error != nullptr && error->isString() && !error->asString().empty()) {
        return true;
    }
    if (const Json* ready = metrics.find("ready"); ready != nullptr && ready->isBool() && !ready->asBool()) {
        return true;
    }
    if (const Json* devices = metrics.find("devices");
        devices != nullptr && devices->isArray() && !devices->items().empty()) {
        bool anyOnline = false;
        for (const Json& device : devices->items()) {
            const Json* online = device.find("online");
            if (online != nullptr && online->isBool() && online->asBool()) {
                anyOnline = true;
                break;
            }
        }
        if (!anyOnline) return true;
    }
    return false;
}

BaseType_t createPollTask(TaskFunction_t entry, const char* name, uint32_t stackBytes, void* arg, UBaseType_t priority,
                          TaskHandle_t* handle)
{
    BaseType_t result =
        xTaskCreateWithCaps(entry, name, stackBytes, arg, priority, handle, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (result != pdPASS) {
        ESP_LOGW(TAG, "PSRAM task allocation failed for %s; using internal RAM", name);
        result = xTaskCreate(entry, name, stackBytes, arg, priority, handle);
    }
    return result;
}

// Hardware resource signature: changes that require recreating the driver instance
// (mode, device class, pin routing, bus speed, or peripheral channel assignment).
std::string hwSignatureOf(const PortConfig& config, const PortAssignment& plan)
{
    if (!plan.ok) return "!" + plan.error;
    std::string signature =
        plan.mode + "|" + config.device + "|b=" + std::to_string(config.settings["baud"].asInt(115200)) +
        "|f=" + std::to_string(config.settings["frequency"].asInt(100000)) +
        "|fi=" + (config.settings["fast_i2c"].asBool(false) ? "1" : "0") + "|u" + std::to_string(plan.uart) + "|l" +
        std::to_string(plan.ledc) + "|t" + std::to_string(plan.ledcTimer) + "|i" + std::to_string(plan.hwI2c);
    // GPIO drivers always expose both pins, so changing settings["pin"] must not
    // tear one down. PWM/servo still route one physical pin and require a rebuild.
    if (plan.mode == "pwm" || plan.mode == "servo") {
        signature += "|p=" + config.settings["pin"].asString("a");
    }
    if (plan.mode == "pwm") {
        signature += "|pf=" + std::to_string(config.settings["freq"].asInt(1000));
    }
    return signature;
}

}  // namespace

esp_err_t PortEngine::init(Board* board, ConfigStore* config, EventBus* events)
{
    board_  = board;
    config_ = config;
    events_ = events;
    std::string error;
    const esp_err_t err = applyAll(&error);
    if (err != ESP_OK) ESP_LOGW(TAG, "restore failed: %s", error.c_str());

    const esp_err_t isr = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (isr != ESP_OK && isr != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "GPIO ISR service unavailable: %s", esp_err_to_name(isr));
    }
    if (createPollTask(fastEntry, "port_fast", kFastTaskStack, this, kFastTaskPriority, &fastTask_) != pdPASS) {
        ESP_LOGE(TAG, "failed to create fast port task");
        return ESP_ERR_NO_MEM;
    }
    for (int id = 0; id < 16; ++id) {
        char name[16];
        std::snprintf(name, sizeof(name), "port_slow_%02d", id);
        TaskHandle_t handle  = nullptr;
        slowArgs_[id].engine = this;
        slowArgs_[id].id     = id;
        if (createPollTask(slowEntry, name, kSlowTaskStack, &slowArgs_[id], kSlowTaskPriority, &handle) != pdPASS) {
            ESP_LOGE(TAG, "failed to create slow port task %d", id);
            return ESP_ERR_NO_MEM;
        }
    }
    for (int id = 0; id < 16; ++id) {
        if (ports_[id].mode == "gpio_in") configureGpioInterrupts(id, true);
    }
    ESP_LOGI(TAG, "poll tasks ready: fast=50ms slow=500ms backoff=2000ms heap=%u psram=%u",
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    return ESP_OK;
}

bool PortEngine::configureGpioInterrupts(int id, bool enabled)
{
    if (id < 0 || id >= 16) return false;
    Runtime& runtime    = ports_[id];
    const GrovePin& pin = kGrovePins[id];
    auto disablePin     = [](gpio_num_t gpio) {
        gpio_isr_handler_remove(gpio);
        gpio_intr_disable(gpio);
        gpio_set_intr_type(gpio, GPIO_INTR_DISABLE);
    };

    if (!enabled) {
        if (!runtime.gpioInterrupts) return true;
        disablePin(pin.a);
        disablePin(pin.b);
        runtime.gpioInterrupts = false;
        return true;
    }
    if (fastTask_ == nullptr) return false;
    if (runtime.gpioInterrupts) return true;

    esp_err_t err = gpio_set_intr_type(pin.a, GPIO_INTR_ANYEDGE);
    if (err == ESP_OK) err = gpio_set_intr_type(pin.b, GPIO_INTR_ANYEDGE);
    if (err == ESP_OK) err = gpio_isr_handler_add(pin.a, gpioIsrEntry, this);
    if (err == ESP_OK) err = gpio_isr_handler_add(pin.b, gpioIsrEntry, this);
    if (err != ESP_OK) {
        disablePin(pin.a);
        disablePin(pin.b);
        ESP_LOGW(TAG, "port %d GPIO interrupt setup failed: %s", id, esp_err_to_name(err));
        return false;
    }
    gpio_intr_enable(pin.a);
    gpio_intr_enable(pin.b);
    runtime.gpioInterrupts = true;
    return true;
}

void PortEngine::releaseExtraBus()
{
    if (extraBus_ != nullptr) {
        i2c_del_master_bus(extraBus_);
        extraBus_   = nullptr;
        extraOwner_ = -1;
    }
}

esp_err_t PortEngine::startPort(int id, const PortConfig& config, const PortAssignment& plan, std::string* error)
{
    Runtime& runtime = ports_[id];
    runtime.driver.reset();
    runtime.link.reset();
    runtime.mode          = plan.mode;
    runtime.device        = config.device;
    runtime.power         = config.power;
    runtime.autoRead      = config.settings["auto_read"].asBool(true);
    runtime.warnings      = plan.warnings;
    runtime.cachedMetrics = Json::object();
    runtime.error.clear();
    runtime.consecutiveErrors = 0;
    runtime.nextPollMs        = 0;
    if (plan.mode == "off") {
        if (config.power || board_->grovePower(static_cast<uint8_t>(id))) {
            const esp_err_t powerErr = board_->setGrovePower(static_cast<uint8_t>(id), config.power);
            runtime.power            = config.power && powerErr == ESP_OK;
            if (powerErr != ESP_OK) {
                runtime.error = "供电控制失败";
                if (error != nullptr && error->empty()) *error = runtime.error;
                return powerErr;
            }
        }
        return ESP_OK;
    }
    const esp_err_t powerErr = board_->setGrovePower(static_cast<uint8_t>(id), config.power);
    if (powerErr != ESP_OK) {
        runtime.error = "供电控制失败";
        if (error != nullptr && error->empty()) *error = runtime.error;
    }
    const GrovePin& pin        = kGrovePins[id];
    const std::string pinSel   = config.settings["pin"].asString("a");
    const gpio_num_t activePin = (pinSel == "b") ? pin.b : pin.a;
    if (plan.mode == "gpio_in" || plan.mode == "gpio_out") {
        runtime.driver = makeGpioDriver(config.device, pin.a, pin.b, plan.mode == "gpio_in", config.settings);
    } else if (plan.mode == "adc") {
        runtime.driver = makeAdcDriver(pin.a, pin.b, config.settings);
    } else if (plan.mode == "pwm" || plan.mode == "servo") {
        runtime.driver = makePwmDriver(activePin, pinSel == "b" ? "b" : "a", plan.ledc, plan.ledcTimer,
                                       config.settings["freq"].asInt(1000), config.settings["duty"].asInt(0),
                                       plan.mode == "servo", config.settings["angle"].asInt(90));
    } else if (plan.mode == "uart") {
        runtime.driver =
            makeUartDriver(config.device, static_cast<uart_port_t>(plan.uart), pin.a, pin.b, config.settings);
    } else if (plan.mode == "rgb") {
        runtime.driver = makeRgbDriver(config.device, pin.a, config.settings);
    } else if (plan.mode == "chain") {
        runtime.driver =
            makeChainDriver(static_cast<uart_port_t>(plan.uart), pin.a, pin.b, config.settings["baud"].asInt(115200));
    } else if (plan.mode == "i2c") {
        const uint32_t frequency = static_cast<uint32_t>(config.settings["frequency"].asInt(100000));
        if (plan.hwI2c == 0) {
            runtime.link = makeHardwareI2c(board_->systemBus(), frequency, true);
        } else if (plan.hwI2c == 1) {
            releaseExtraBus();
            i2c_master_bus_config_t bus      = {};
            bus.i2c_port                     = I2C_NUM_1;
            bus.sda_io_num                   = pin.a;
            bus.scl_io_num                   = pin.b;
            bus.clk_source                   = I2C_CLK_SRC_DEFAULT;
            bus.glitch_ignore_cnt            = 7;
            bus.flags.enable_internal_pullup = true;
            if (i2c_new_master_bus(&bus, &extraBus_) != ESP_OK) {
                runtime.error = "硬件 I2C1 初始化失败";
                if (error != nullptr) *error = runtime.error;
                return ESP_FAIL;
            }
            extraOwner_  = id;
            runtime.link = makeHardwareI2c(extraBus_, frequency, false);
        } else {
            runtime.link = makeSoftwareI2c(pin.a, pin.b, frequency);
        }
        runtime.driver = makeI2cDriver(config.device, std::move(runtime.link), plan.hwI2c == 0, config.settings);
    }
    if (runtime.driver != nullptr) {
        runtime.cachedMetrics = runtime.driver->metrics();
        configureGpioInterrupts(id, plan.mode == "gpio_in");
    }
    return runtime.error.empty() ? ESP_OK : ESP_FAIL;
}

esp_err_t PortEngine::applyAll(std::string* error)
{
    std::lock_guard<std::mutex> applyLock(applyMutex_);
    std::array<std::unique_lock<std::mutex>, 16> ioLocks;
    for (int id = 0; id < 16; ++id) ioLocks[static_cast<size_t>(id)] = std::unique_lock<std::mutex>(ports_[id].ioMutex);
    std::unique_lock<std::mutex> lock(mutex_);
    const HubConfig config = config_->get();
    std::vector<PortRequest> requests;
    for (const PortConfig& port : config.ports) {
        if (port.mode == "off") continue;
        const int freq = port.mode == "servo" ? 50 : port.settings["freq"].asInt(1000);
        requests.push_back({port.id, port.mode, port.settings["fast_i2c"].asBool(false), freq});
    }
    const std::vector<PortAssignment> plan = planResources(requests);

    // Pass 1: stop every port whose hardware assignment changed so peripherals
    // (UART, LEDC, I2C1) are free before anything starts in pass 2.
    bool hwChanged[16] = {};
    for (int id = 0; id < 16; ++id) {
        const size_t index       = static_cast<size_t>(id);
        const std::string nextHw = hwSignatureOf(config.ports[index], plan[index]);
        hwChanged[id]            = nextHw != ports_[id].hwSignature;
        if (!hwChanged[id]) continue;
        configureGpioInterrupts(id, false);
        ports_[id].driver.reset();
        ports_[id].link.reset();
        if (extraOwner_ == id) releaseExtraBus();
        ports_[id].hwSignature = nextHw;
    }

    esp_err_t result = ESP_OK;
    for (int id = 0; id < 16; ++id) {
        const size_t index     = static_cast<size_t>(id);
        const PortConfig& port = config.ports[index];
        Runtime& runtime       = ports_[id];
        if (!plan[index].ok) {
            runtime.error = plan[index].error;
            runtime.mode  = port.mode;
            if (error != nullptr) *error = runtime.error;
            result = ESP_FAIL;
            continue;
        }
        if (hwChanged[id]) {
            if (startPort(id, port, plan[index], error) != ESP_OK) {
                runtime.hwSignature.clear();  // retry on next apply
                result = ESP_FAIL;
            }
            continue;
        }
        // Same hardware mode: update power and hot-reconfigure running driver in-place if supported!
        runtime.autoRead = port.settings["auto_read"].asBool(true);
        if (runtime.power != port.power) {
            if (board_->setGrovePower(static_cast<uint8_t>(id), port.power) == ESP_OK) {
                runtime.power = port.power;
                runtime.error.clear();
            } else {
                runtime.error = "供电控制失败";
                if (error != nullptr && error->empty()) *error = runtime.error;
                result = ESP_FAIL;
            }
        }
        if (runtime.driver != nullptr && port.mode != "off") {
            if (runtime.driver->reconfigure(port.settings)) {
                runtime.cachedMetrics = runtime.driver->metrics();
            }
        }
    }
    lock.unlock();
    markStateDirty();
    return result;
}

Json PortEngine::state() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    Json ports = Json::array();
    for (int id = 0; id < 16; ++id) {
        const Runtime& runtime = ports_[id];
        Json item              = Json::object();
        item["id"]             = Json::number(id);
        item["mode"]           = Json::string(runtime.mode);
        item["device"]         = Json::string(runtime.device);
        item["power"]          = Json::boolean(runtime.power);
        item["auto_read"]      = Json::boolean(runtime.autoRead);
        item["error"]          = Json::string(runtime.error);
        Json warnings          = Json::array();
        for (const std::string& warning : runtime.warnings) warnings.push(Json::string(warning));
        item["warnings"]    = std::move(warnings);
        item["metrics"]     = runtime.cachedMetrics.isObject() ? runtime.cachedMetrics : Json::object();
        const GrovePin& pin = kGrovePins[id];
        item["pin_a"]       = Json::number(pin.a);
        item["pin_b"]       = Json::number(pin.b);
        ports.push(std::move(item));
    }
    return ports;
}

Json PortEngine::portState(int id) const
{
    if (id < 0 || id >= 16) return Json::object();
    const HubConfig cfg = config_ != nullptr ? config_->get() : defaultConfig();
    std::lock_guard<std::mutex> lock(mutex_);
    const Runtime& runtime = ports_[id];
    Json item              = Json::object();
    item["id"]             = Json::number(id);
    item["mode"]           = Json::string(runtime.mode);
    item["device"]         = Json::string(runtime.device);
    item["power"]          = Json::boolean(runtime.power);
    item["auto_read"]      = Json::boolean(runtime.autoRead);
    item["error"]          = Json::string(runtime.error);
    Json warnings          = Json::array();
    for (const std::string& warning : runtime.warnings) warnings.push(Json::string(warning));
    item["warnings"]    = std::move(warnings);
    item["metrics"]     = runtime.cachedMetrics.isObject() ? runtime.cachedMetrics : Json::object();
    item["settings"]    = cfg.ports[static_cast<size_t>(id)].settings;
    const GrovePin& pin = kGrovePins[id];
    item["pin_a"]       = Json::number(pin.a);
    item["pin_b"]       = Json::number(pin.b);
    return item;
}

esp_err_t PortEngine::setPort(const Json& patch, std::string* error)
{
    const int id = patch["id"].asInt(-1);
    if (id < 0 || id >= 16) {
        if (error != nullptr) *error = "端口号超出 0-15";
        return ESP_ERR_INVALID_ARG;
    }
    Json configPatch = Json::object();
    Json ports       = Json::array();
    Json item        = patch;
    if (item.find("id") == nullptr) item["id"] = Json::number(id);
    if (item.find("device") != nullptr && item.find("mode") == nullptr) {
        const std::string mode = catalogMode(item["device"].asString());
        if (!mode.empty()) item["mode"] = Json::string(mode);
    }
    ports.push(std::move(item));
    configPatch["ports"] = std::move(ports);
    const esp_err_t err  = config_->update(configPatch, error);
    if (err != ESP_OK) return err;
    const esp_err_t applyErr = applyAll(error);
    markStateDirty();
    publishState(true);
    return applyErr;
}

esp_err_t PortEngine::powerOffAll(std::string* error)
{
    Json configPatch = Json::object();
    Json ports       = Json::array();
    for (int id = 0; id < 16; ++id) {
        Json item     = Json::object();
        item["id"]    = Json::number(id);
        item["power"] = Json::boolean(false);
        ports.push(std::move(item));
    }
    configPatch["ports"] = std::move(ports);
    const esp_err_t err  = config_->update(configPatch, error);
    if (err != ESP_OK) return err;
    const esp_err_t applyErr = applyAll(error);
    markStateDirty();
    publishState(true);
    return applyErr;
}

esp_err_t PortEngine::action(int id, const Json& request, Json& response, std::string* error)
{
    std::lock_guard<std::mutex> applyLock(applyMutex_);
    if (id < 0 || id >= 16) {
        if (error != nullptr) *error = "端口号超出 0-15";
        return ESP_ERR_INVALID_ARG;
    }
    std::lock_guard<std::mutex> ioLock(ports_[id].ioMutex);
    std::shared_ptr<PortDriver> driver;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ports_[id].driver == nullptr) {
            if (error != nullptr) *error = "端口没有活动设备";
            return ESP_ERR_INVALID_STATE;
        }
        driver = ports_[id].driver;
    }
    std::string local;
    const esp_err_t err = driver->action(request, response, local);
    if (err != ESP_OK) {
        if (error != nullptr) *error = local;
        return err;
    }
    Json updated = driver->metrics();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ports_[id].driver == driver) {
            ports_[id].cachedMetrics     = std::move(updated);
            ports_[id].consecutiveErrors = 0;
            ports_[id].nextPollMs        = 0;
        }
    }
    markStateDirty();
    publishState(true);
    return ESP_OK;
}

void PortEngine::fastEntry(void* arg)
{
    static_cast<PortEngine*>(arg)->fastPoll();
}

void PortEngine::slowEntry(void* arg)
{
    auto* slowArg = static_cast<SlowTaskArg*>(arg);
    if (slowArg == nullptr || slowArg->engine == nullptr) return;
    slowArg->engine->slowPoll(slowArg->id);
}

void IRAM_ATTR PortEngine::gpioIsrEntry(void* arg)
{
    auto* engine = static_cast<PortEngine*>(arg);
    if (engine == nullptr || engine->fastTask_ == nullptr) return;
    BaseType_t higherPriorityTaskWoken = pdFALSE;
    vTaskNotifyGiveFromISR(engine->fastTask_, &higherPriorityTaskWoken);
    if (higherPriorityTaskWoken == pdTRUE) portYIELD_FROM_ISR();
}

void PortEngine::fastPoll()
{
    while (true) {
        const uint32_t notified = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kFastPollMs));
        for (int id = 0; id < 16; ++id) pollPort(id, PollLane::Fast);
        publishState(notified != 0);
    }
}

void PortEngine::slowPoll(int id)
{
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(kSlowSchedulerTickMs));
        const int64_t now = esp_timer_get_time() / 1000;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const Runtime& runtime = ports_[id];
            if (runtime.driver == nullptr || !runtime.autoRead || !isSlowPollMode(runtime.mode) ||
                now < runtime.nextPollMs) {
                continue;
            }
        }
        pollPort(id, PollLane::Slow);
        publishState(false);
    }
}

void PortEngine::pollPort(int id, PollLane lane)
{
    if (id < 0 || id >= 16) return;
    std::shared_ptr<PortDriver> driver;
    bool changed = false;
    {
        std::lock_guard<std::mutex> ioLock(ports_[id].ioMutex);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const Runtime& runtime = ports_[id];
            const bool laneMatches =
                lane == PollLane::Fast ? isFastPollMode(runtime.mode) : isSlowPollMode(runtime.mode);
            if (runtime.driver == nullptr || !runtime.autoRead || !laneMatches) return;
            driver = runtime.driver;
        }
        Json metrics      = driver->metrics();
        const bool failed = metricsFailed(metrics);
        const int64_t now = esp_timer_get_time() / 1000;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            Runtime& runtime = ports_[id];
            if (runtime.driver == driver) {
                if (lane == PollLane::Slow) {
                    if (failed) {
                        if (runtime.consecutiveErrors < UINT8_MAX) ++runtime.consecutiveErrors;
                        runtime.nextPollMs =
                            now +
                            (runtime.consecutiveErrors >= kFailuresBeforeBackoff ? kFailureBackoffMs : kSlowPollMs);
                    } else {
                        runtime.consecutiveErrors = 0;
                        runtime.nextPollMs        = now + kSlowPollMs;
                    }
                }
                const std::string previous = runtime.cachedMetrics.dump();
                const std::string next     = metrics.dump();
                if (next != previous) {
                    runtime.cachedMetrics = std::move(metrics);
                    changed               = true;
                }
            }
        }
        driver.reset();
    }
    if (changed) markStateDirty();
}

void PortEngine::markStateDirty()
{
    stateDirty_.store(true);
}

void PortEngine::publishState(bool force)
{
    std::lock_guard<std::mutex> lock(publishMutex_);
    const int64_t now = esp_timer_get_time() / 1000;
    if (!force) {
        if (lastPublishMs_ != 0 && now - lastPublishMs_ < static_cast<int64_t>(kPublishMinIntervalMs)) return;
        if (!stateDirty_.exchange(false)) return;
    } else {
        stateDirty_.store(false);
    }

    const int64_t snapshotStart = esp_timer_get_time();
    Json snapshot               = state();
    const int64_t dumpStart     = esp_timer_get_time();
    std::string text            = snapshot.dump();
    const int64_t dumpEnd       = esp_timer_get_time();
    if (text == publishedState_) return;

    publishedState_ = text;
    lastPublishMs_  = now;
    ESP_LOGD(TAG, "ports publish bytes=%u snapshot_us=%lld dump_us=%lld", static_cast<unsigned>(text.size()),
             static_cast<long long>(dumpStart - snapshotStart), static_cast<long long>(dumpEnd - dumpStart));
    if (events_ != nullptr) events_->publish("ports", snapshot);
}

}  // namespace hub
