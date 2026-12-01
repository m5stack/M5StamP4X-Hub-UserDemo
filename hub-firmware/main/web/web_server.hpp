#pragma once

#include "core/api.hpp"
#include "core/event_bus.hpp"
#include "esp_err.h"

namespace hub {

class WebServer {
public:
    esp_err_t start(Services* services, EventBus* events);
};

}  // namespace hub
