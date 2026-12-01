#include "rgb_pool.hpp"

#include <algorithm>
#include <limits>

#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace hub {
namespace {
constexpr const char* TAG        = "rgb";
constexpr int kChannelCount      = 4;
constexpr uint32_t kResolutionHz = 10000000;
constexpr int kTransmitTimeoutMs = 100;

rmt_symbol_word_t symbol(uint16_t high, uint16_t low)
{
    rmt_symbol_word_t word = {};
    word.level0            = 1;
    word.duration0         = high;
    word.level1            = 0;
    word.duration1         = low;
    return word;
}

bool successful(esp_err_t err)
{
    return err == ESP_OK;
}
}  // namespace

RgbPool::Channel::~Channel()
{
    auto handle        = static_cast<rmt_channel_handle_t>(channel);
    auto encoderHandle = static_cast<rmt_encoder_handle_t>(encoder);
    if (handle != nullptr) {
        if (enabled) {
            rmt_tx_wait_all_done(handle, kTransmitTimeoutMs);
            rmt_disable(handle);
        }
        rmt_del_channel(handle);
    }
    if (encoderHandle != nullptr) rmt_del_encoder(encoderHandle);
}

RgbPool& RgbPool::instance()
{
    static RgbPool pool;
    return pool;
}

std::shared_ptr<RgbPool::Channel> RgbPool::createChannel(gpio_num_t pin)
{
    auto result                              = std::make_shared<Channel>();
    rmt_bytes_encoder_config_t encoderConfig = {};
    encoderConfig.bit0                       = symbol(3, 9);
    encoderConfig.bit1                       = symbol(9, 3);
    encoderConfig.flags.msb_first            = 1;
    auto* encoder                            = reinterpret_cast<rmt_encoder_handle_t*>(&result->encoder);
    if (rmt_new_bytes_encoder(&encoderConfig, encoder) != ESP_OK) {
        ESP_LOGE(TAG, "RMT encoder allocation failed for GPIO %d", static_cast<int>(pin));
        return nullptr;
    }

    rmt_tx_channel_config_t config = {};
    config.gpio_num                = pin;
    config.clk_src                 = RMT_CLK_SRC_DEFAULT;
    config.resolution_hz           = kResolutionHz;
    config.mem_block_symbols       = 64;
    config.trans_queue_depth       = 2;
    auto* channel                  = reinterpret_cast<rmt_channel_handle_t*>(&result->channel);
    if (rmt_new_tx_channel(&config, channel) != ESP_OK) {
        ESP_LOGE(TAG, "RMT channel allocation failed for GPIO %d", static_cast<int>(pin));
        return nullptr;
    }
    result->pin        = pin;
    result->currentPin = pin;
    result->enabled    = rmt_enable(static_cast<rmt_channel_handle_t>(result->channel)) == ESP_OK;
    if (!result->enabled) {
        ESP_LOGE(TAG, "RMT enable failed for GPIO %d", static_cast<int>(pin));
        return nullptr;
    }
    return result;
}

int RgbPool::attach(gpio_num_t pin, std::function<void(std::vector<uint8_t>&)> prepare)
{
    if (!started_) {
        mutex_ = xSemaphoreCreateMutex();
        if (mutex_ == nullptr) {
            ESP_LOGE(TAG, "RGB pool mutex allocation failed");
            return -1;
        }
        started_ = true;
        if (xTaskCreate(taskEntry, "rgb_pool", 4096, this, 4, nullptr) != pdPASS) {
            ESP_LOGE(TAG, "RGB pool task creation failed");
        }
    }

    xSemaphoreTake(static_cast<SemaphoreHandle_t>(mutex_), portMAX_DELAY);
    std::shared_ptr<Channel> channel;
    for (auto& slot : channels_) {
        if (slot == nullptr) {
            slot    = createChannel(pin);
            channel = slot;
            break;
        }
    }

    if (channel == nullptr) {
        // The hardware exposes four RMT TX channels. Additional strips share
        // the least-populated channel and are switched while it is disabled.
        size_t bestUse = std::numeric_limits<size_t>::max();
        for (auto& slot : channels_) {
            if (slot == nullptr) continue;
            const size_t use = static_cast<size_t>(std::count_if(
                strips_.begin(), strips_.end(), [&](const auto& strip) { return strip->channel == slot; }));
            if (use < bestUse) {
                bestUse = use;
                channel = slot;
            }
        }
        if (channel != nullptr) {
            ESP_LOGW(TAG, "RMT channel pool full; strip shares GPIO %d channel", static_cast<int>(channel->pin));
        }
    }

    if (channel == nullptr) {
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(mutex_));
        return -1;
    }

    auto strip     = std::make_shared<Strip>();
    strip->id      = next_++;
    strip->pin     = pin;
    strip->prepare = std::move(prepare);
    strip->channel = std::move(channel);
    strip->channel->users.fetch_add(1);
    const int id = strip->id;
    strips_.push_back(std::move(strip));
    xSemaphoreGive(static_cast<SemaphoreHandle_t>(mutex_));
    return id;
}

void RgbPool::detach(int id)
{
    if (mutex_ == nullptr) return;

    std::shared_ptr<Strip> removed;
    std::shared_ptr<Channel> removedChannel;
    xSemaphoreTake(static_cast<SemaphoreHandle_t>(mutex_), portMAX_DELAY);
    const auto it = std::find_if(strips_.begin(), strips_.end(), [id](const auto& strip) { return strip->id == id; });
    if (it != strips_.end()) {
        removed        = *it;
        removedChannel = removed->channel;
        removed->active.store(false);
        removedChannel->users.fetch_sub(1);
        strips_.erase(it);
    }
    xSemaphoreGive(static_cast<SemaphoreHandle_t>(mutex_));

    if (removed != nullptr) {
        // Wait for an in-flight render/transmit before the owning driver is
        // destroyed. The callback itself never runs while the pool mutex is held.
        std::lock_guard<std::mutex> useLock(removed->useMutex);

        xSemaphoreTake(static_cast<SemaphoreHandle_t>(mutex_), portMAX_DELAY);
        const bool stillUsed = std::any_of(strips_.begin(), strips_.end(),
                                           [&](const auto& strip) { return strip->channel == removedChannel; });
        if (!stillUsed) {
            for (auto& slot : channels_) {
                if (slot == removedChannel) {
                    slot.reset();
                    break;
                }
            }
        }
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(mutex_));
    }
}

void RgbPool::taskEntry(void* arg)
{
    static_cast<RgbPool*>(arg)->task();
}

void RgbPool::transmit(Strip& strip, const std::vector<uint8_t>& frame)
{
    auto channel = strip.channel;
    if (channel == nullptr) return;
    auto handle  = static_cast<rmt_channel_handle_t>(channel->channel);
    auto encoder = static_cast<rmt_encoder_handle_t>(channel->encoder);
    if (handle == nullptr || encoder == nullptr) return;

    auto fail = [&](const char* operation, esp_err_t err) {
        if (!channel->failureLogged) {
            ESP_LOGE(TAG, "%s failed on RMT channel GPIO %d: %s", operation, static_cast<int>(channel->pin),
                     esp_err_to_name(err));
            channel->failureLogged = true;
        }
    };

    if (channel->enabled) {
        const esp_err_t err = rmt_tx_wait_all_done(handle, kTransmitTimeoutMs);
        if (!successful(err)) {
            fail("wait before switch", err);
            return;
        }
    }

    const bool shared = channel->users.load() > 1;
    if (shared || channel->currentPin != strip.pin) {
        if (channel->enabled) {
            esp_err_t err = rmt_disable(handle);
            if (!successful(err)) {
                fail("disable", err);
                return;
            }
            channel->enabled = false;
        }
        esp_err_t err = rmt_tx_switch_gpio(handle, strip.pin, false);
        if (!successful(err)) {
            fail("switch GPIO", err);
            return;
        }
        channel->currentPin = strip.pin;
    }

    if (!channel->enabled) {
        const esp_err_t err = rmt_enable(handle);
        if (!successful(err)) {
            fail("enable", err);
            return;
        }
        channel->enabled = true;
    }

    esp_err_t err = rmt_encoder_reset(encoder);
    if (!successful(err)) {
        fail("encoder reset", err);
        return;
    }
    rmt_transmit_config_t transmitConfig = {};
    transmitConfig.loop_count            = 0;
    err                                  = rmt_transmit(handle, encoder, frame.data(), frame.size(), &transmitConfig);
    if (!successful(err)) {
        fail("transmit", err);
        return;
    }
    err = rmt_tx_wait_all_done(handle, kTransmitTimeoutMs);
    if (!successful(err)) {
        fail("wait", err);
        return;
    }
    // WS2812/SK6812 latch requires the line to remain low for more than 80 us.
    esp_rom_delay_us(100);
    channel->failureLogged = false;
}

void RgbPool::task()
{
    while (true) {
        std::vector<std::shared_ptr<Strip>> snapshot;
        xSemaphoreTake(static_cast<SemaphoreHandle_t>(mutex_), portMAX_DELAY);
        snapshot = strips_;
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(mutex_));

        bool sentAny = false;
        for (const auto& strip : snapshot) {
            if (strip == nullptr || !strip->active.load()) continue;
            std::lock_guard<std::mutex> useLock(strip->useMutex);
            if (!strip->active.load()) continue;
            std::vector<uint8_t> frame;
            if (strip->prepare) strip->prepare(frame);
            if (frame.empty()) continue;
            transmit(*strip, frame);
            sentAny = true;
        }
        vTaskDelay(pdMS_TO_TICKS(sentAny ? 20 : 50));
    }
}

}  // namespace hub
