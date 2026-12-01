#include "config_store.hpp"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace hub {
namespace {
constexpr const char* TAG        = "config";
constexpr const char* kNamespace = "hub_cfg";
constexpr const char* kKey       = "json";
}  // namespace

esp_err_t ConfigStore::init()
{
    std::lock_guard<std::mutex> lock(mutex_);
    config_             = defaultConfig();
    nvs_handle_t handle = 0;
    esp_err_t err       = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ready_ = true;
        return ESP_OK;
    }
    if (err != ESP_OK) return err;
    size_t size = 0;
    err         = nvs_get_blob(handle, kKey, nullptr, &size);
    if (err == ESP_OK && size > 0) {
        std::string text(size, '\0');
        err = nvs_get_blob(handle, kKey, text.data(), &size);
        if (err == ESP_OK) {
            text.resize(size);
            std::string parseError;
            HubConfig loaded = config_;
            if (!configFromText(text, loaded, &parseError)) {
                ESP_LOGW(TAG, "stored config ignored: %s", parseError.c_str());
            } else {
                config_ = std::move(loaded);
            }
        }
    }
    nvs_close(handle);
    ready_ = true;
    return ESP_OK;
}

HubConfig ConfigStore::get() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}

esp_err_t ConfigStore::write(const HubConfig& config)
{
    const std::string text = configToJson(config, true).dump();
    nvs_handle_t handle    = 0;
    esp_err_t err          = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(handle, kKey, text.data(), text.size());
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

esp_err_t ConfigStore::save(const HubConfig& config)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const esp_err_t err = write(config);
    if (err == ESP_OK) config_ = config;
    return err;
}

esp_err_t ConfigStore::update(const Json& patch, std::string* error)
{
    std::lock_guard<std::mutex> lock(mutex_);
    HubConfig next = config_;
    if (!configFromJson(patch, next, error)) return ESP_ERR_INVALID_ARG;
    const esp_err_t err = write(next);
    if (err == ESP_OK) config_ = std::move(next);
    return err;
}

std::string ConfigStore::exportText() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return configToJson(config_).dump();
}

esp_err_t ConfigStore::importText(const std::string& text, std::string* error)
{
    std::lock_guard<std::mutex> lock(mutex_);
    HubConfig next = config_;
    if (!configFromText(text, next, error)) return ESP_ERR_INVALID_ARG;
    const esp_err_t err = write(next);
    if (err == ESP_OK) config_ = std::move(next);
    return err;
}

esp_err_t ConfigStore::factoryReset()
{
    std::lock_guard<std::mutex> lock(mutex_);
    config_             = defaultConfig();
    nvs_handle_t handle = 0;
    esp_err_t err       = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    nvs_erase_all(handle);
    err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

}  // namespace hub
