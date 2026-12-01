#include "drivers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

#include "rgb_pool.hpp"
#include "util.hpp"

namespace hub {
namespace {

struct RgbSettings {
    int count          = 8;
    std::string order  = "grb";
    int brightness     = 64;
    std::string effect = "solid";
    uint8_t red        = 0;
    uint8_t green      = 170;
    uint8_t blue       = 255;
    int speed          = 30;
    std::vector<uint8_t> pixels;
};

class RgbDriver : public PortDriver {
public:
    RgbDriver(std::string device, gpio_num_t pin, const Json& settings) : device_(std::move(device))
    {
        if (device_ == "m5.unit.hex") settings_.count = 37;
        load(settings);
        resize();
        poolId_ = RgbPool::instance().attach(pin, [this](std::vector<uint8_t>& frame) { render(frame); });
    }
    ~RgbDriver() override
    {
        if (poolId_ >= 0) RgbPool::instance().detach(poolId_);
    }
    bool reconfigure(const Json& settings) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        load(settings);
        return true;
    }
    Json metrics() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return metricsUnlocked();
    }
    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string name = request["action"].asString("set");
        if (name == "pixels") {
            const Json* pixels = request.find("pixels");
            if (pixels == nullptr || !pixels->isArray()) {
                error = "pixels 必须是数组";
                return ESP_ERR_INVALID_ARG;
            }
            settings_.count = std::clamp(static_cast<int>(pixels->items().size()), 1, 512);
            resize();
            for (size_t i = 0; i < static_cast<size_t>(settings_.count); ++i) {
                const Json& pixel = pixels->items()[i];
                if (!pixel.isArray() || pixel.items().size() < 3) continue;
                settings_.pixels[i * 3]     = static_cast<uint8_t>(pixel.items()[0].asInt());
                settings_.pixels[i * 3 + 1] = static_cast<uint8_t>(pixel.items()[1].asInt());
                settings_.pixels[i * 3 + 2] = static_cast<uint8_t>(pixel.items()[2].asInt());
            }
            settings_.effect = "solid";
            response         = metricsUnlocked();
            return ESP_OK;
        }
        load(request);
        if (settings_.effect == "solid") fill(settings_.red, settings_.green, settings_.blue);
        response = metricsUnlocked();
        return ESP_OK;
    }

private:
    Json metricsUnlocked() const
    {
        Json json          = Json::object();
        json["count"]      = Json::number(settings_.count);
        json["order"]      = Json::string(settings_.order);
        json["effect"]     = Json::string(settings_.effect);
        json["brightness"] = Json::number(settings_.brightness);
        json["speed"]      = Json::number(settings_.speed);
        char color[8];
        std::snprintf(color, sizeof(color), "#%02x%02x%02x", settings_.red, settings_.green, settings_.blue);
        json["color"] = Json::string(color);
        return json;
    }
    void load(const Json& json)
    {
        if (json.find("count") != nullptr) settings_.count = std::clamp(json["count"].asInt(settings_.count), 1, 512);
        if (json.find("order") != nullptr) settings_.order = json["order"].asString(settings_.order);
        if (json.find("brightness") != nullptr)
            settings_.brightness = std::clamp(json["brightness"].asInt(settings_.brightness), 0, 255);
        if (json.find("effect") != nullptr) settings_.effect = json["effect"].asString(settings_.effect);
        if (json.find("speed") != nullptr) settings_.speed = std::clamp(json["speed"].asInt(settings_.speed), 1, 100);
        if (json.find("color") != nullptr)
            parseColor(json["color"].asString(), settings_.red, settings_.green, settings_.blue);
        resize();
        if (settings_.effect == "solid") fill(settings_.red, settings_.green, settings_.blue);
    }
    void resize()
    {
        settings_.pixels.resize(static_cast<size_t>(settings_.count) * 3);
    }
    void fill(uint8_t red, uint8_t green, uint8_t blue)
    {
        for (int i = 0; i < settings_.count; ++i) {
            settings_.pixels[static_cast<size_t>(i) * 3]     = red;
            settings_.pixels[static_cast<size_t>(i) * 3 + 1] = green;
            settings_.pixels[static_cast<size_t>(i) * 3 + 2] = blue;
        }
    }
    void animate()
    {
        phase_ = (phase_ + settings_.speed) % 1024;
        if (settings_.effect == "rainbow" || settings_.effect == "chase" || settings_.effect == "gradient") {
            for (int i = 0; i < settings_.count; ++i) {
                const int hue = (settings_.effect == "chase" ? phase_ : phase_ + i * 8) % 256;
                uint8_t red = 0, green = 0, blue = 0;
                wheel(hue, red, green, blue);
                if (settings_.effect == "chase" && i != (phase_ / 4) % std::max(settings_.count, 1)) {
                    red = green = blue = 0;
                }
                settings_.pixels[static_cast<size_t>(i) * 3]     = red;
                settings_.pixels[static_cast<size_t>(i) * 3 + 1] = green;
                settings_.pixels[static_cast<size_t>(i) * 3 + 2] = blue;
            }
        } else if (settings_.effect == "breath" || settings_.effect == "blink") {
            const int wave  = settings_.effect == "blink" ? ((phase_ / 32) % 2) * 255
                                                          : (phase_ % 256 < 128 ? phase_ % 128 : 255 - (phase_ % 256));
            const int level = settings_.effect == "breath" ? wave * 2 : wave;
            fill(scale(settings_.red, level), scale(settings_.green, level), scale(settings_.blue, level));
        }
    }
    static uint8_t scale(uint8_t value, int level)
    {
        return static_cast<uint8_t>(value * std::clamp(level, 0, 255) / 255);
    }
    static void wheel(int position, uint8_t& red, uint8_t& green, uint8_t& blue)
    {
        position &= 255;
        if (position < 85) {
            red   = static_cast<uint8_t>(position * 3);
            green = static_cast<uint8_t>(255 - position * 3);
            blue  = 0;
        } else if (position < 170) {
            position -= 85;
            red   = static_cast<uint8_t>(255 - position * 3);
            green = 0;
            blue  = static_cast<uint8_t>(position * 3);
        } else {
            position -= 170;
            red   = 0;
            green = static_cast<uint8_t>(position * 3);
            blue  = static_cast<uint8_t>(255 - position * 3);
        }
    }
    void render(std::vector<uint8_t>& frame)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        animate();
        const bool rgbw    = settings_.order == "rgbw";
        const bool grbw    = settings_.order == "grbw";
        const int channels = (rgbw || grbw) ? 4 : 3;
        frame.assign(static_cast<size_t>(settings_.count) * static_cast<size_t>(channels), 0);
        for (int i = 0; i < settings_.count; ++i) {
            const uint8_t red   = scale(settings_.pixels[static_cast<size_t>(i) * 3], settings_.brightness);
            const uint8_t green = scale(settings_.pixels[static_cast<size_t>(i) * 3 + 1], settings_.brightness);
            const uint8_t blue  = scale(settings_.pixels[static_cast<size_t>(i) * 3 + 2], settings_.brightness);
            uint8_t* out        = frame.data() + static_cast<size_t>(i) * static_cast<size_t>(channels);
            if (settings_.order == "rgb" || rgbw) {
                // RGBW: R,G,B,W (white channel remains 0).
                out[0] = red;
                out[1] = green;
                out[2] = blue;
            } else if (grbw) {
                // SK6812 RGBW uses G,R,B,W in its wire order.
                out[0] = green;
                out[1] = red;
                out[2] = blue;
            } else {
                out[0] = green;
                out[1] = red;
                out[2] = blue;
            }
        }
    }

    mutable std::mutex mutex_;
    std::string device_;
    RgbSettings settings_;
    int poolId_ = -1;
    int phase_  = 0;
};

}  // namespace

std::unique_ptr<PortDriver> makeRgbDriver(const std::string& device, gpio_num_t pin, const Json& settings)
{
    return std::make_unique<RgbDriver>(device, pin, settings);
}

}  // namespace hub
