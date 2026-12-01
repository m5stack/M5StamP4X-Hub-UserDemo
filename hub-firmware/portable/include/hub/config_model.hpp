#pragma once

#include <string>
#include <vector>

#include "hub/json.hpp"

namespace hub {

constexpr int kConfigSchema = 1;

struct PortConfig {
    int id           = 0;
    bool power       = false;
    std::string mode = "off";
    std::string device;
    Json settings = Json::object();
};

struct HubConfig {
    int schema       = kConfigSchema;
    std::string name = "StamP4X Hub";
    std::string password;      // "sha256$<salt>$<hex>"; empty until changed from default
    std::string apiToken;      // Persistent API token stored in NVS (survives reboot)
    bool openPortApi = false;  // Allow unauthenticated LAN HTTP access to port read/control APIs

    bool apEnabled = true;
    std::string apSsid;      // Empty uses default "M5-P4X-Hub-XXXX"
    std::string apPassword;  // Empty = open AP; 8..63 chars = WPA2-PSK
    int apChannel = 6;

    bool staEnabled = false;
    std::string staSsid;
    std::string staPassword;

    std::vector<PortConfig> ports;
};

HubConfig defaultConfig();
// Public form (API, export): no secrets, only `*_set` flags. Storage form
// (NVS) includes password hash, api_token, and Wi-Fi credentials.
Json configToJson(const HubConfig& config, bool forStorage = false);
bool configFromJson(const Json& json, HubConfig& config, std::string* error);
bool configFromText(const std::string& text, HubConfig& config, std::string* error);

}  // namespace hub
