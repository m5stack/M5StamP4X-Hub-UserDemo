#pragma once

#include <functional>
#include <string>

#include "board/board.hpp"
#include "config_store.hpp"
#include "hub/json.hpp"
#include "net/network.hpp"
#include "port_engine.hpp"
#include "system/auth.hpp"
#include "system/power.hpp"
#include "system/usb_storage.hpp"

namespace hub {

struct ApiResult {
    int code  = 200;
    Json body = Json::object();
};

struct Services {
    Board* board            = nullptr;
    ConfigStore* config     = nullptr;
    PortEngine* ports       = nullptr;
    NetworkManager* network = nullptr;
    PowerMonitor* power     = nullptr;
    AuthService* auth       = nullptr;
    UsbStorage* usb         = nullptr;
};

ApiResult invokeApi(Services& services, const std::string& method, const Json& params, const std::string& token);

}  // namespace hub
