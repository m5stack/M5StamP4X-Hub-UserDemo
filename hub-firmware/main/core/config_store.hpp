#pragma once

#include <mutex>
#include <string>

#include "esp_err.h"
#include "hub/config_model.hpp"

namespace hub {

class ConfigStore {
public:
    esp_err_t init();
    HubConfig get() const;
    esp_err_t save(const HubConfig& config);
    esp_err_t update(const Json& patch, std::string* error);
    std::string exportText() const;
    esp_err_t importText(const std::string& text, std::string* error);
    esp_err_t factoryReset();

private:
    esp_err_t write(const HubConfig& config);

    mutable std::mutex mutex_;
    HubConfig config_;
    bool ready_ = false;
};

}  // namespace hub
