#pragma once

#include <atomic>
#include <mutex>
#include <string>

#include "board/board.hpp"
#include "esp_eth.h"
#include "esp_netif.h"
#include "hub/json.hpp"

namespace hub {

class ConfigStore;

class NetworkManager {
public:
    esp_err_t start(Board* board, ConfigStore* config);
    esp_err_t applyWifi(std::string* error = nullptr);
    esp_err_t scanWifi(Json& networksOut, std::string* error = nullptr);
    Json status() const;
    std::string hostname() const;
    std::string mac() const;
    std::string primaryUrl() const;
    void announce();
    void startCaptiveDns();

private:
    void startEthernet();
    void initWifi();
    static void wifiEntry(void* arg);
    static void ethHandler(void* arg, esp_event_base_t base, int32_t id, void* data);
    static void wifiHandler(void* arg, esp_event_base_t base, int32_t id, void* data);
    static void ipHandler(void* arg, esp_event_base_t base, int32_t id, void* data);
    void ensureMdns();
    void maybeLinkLocal();
    void setLed();
    std::string primaryUrlUnlocked() const;

    Board* board_        = nullptr;
    ConfigStore* config_ = nullptr;
    mutable std::mutex mutex_;
    mutable std::mutex wifiOpMutex_;
    esp_netif_t* ethNetif_      = nullptr;
    esp_netif_t* apNetif_       = nullptr;
    esp_netif_t* staNetif_      = nullptr;
    esp_eth_handle_t ethHandle_ = nullptr;
    bool wifiInited_            = false;
    bool wifiStarted_           = false;
    std::atomic<bool> scanning_{false};
    bool ethLink_              = false;
    bool ethIpReady_           = false;
    bool linkLocal_            = false;
    bool apEnabled_            = true;
    bool apReady_              = false;
    bool apSecure_             = false;
    int apChannel_             = 6;
    bool staEnabled_           = false;
    bool staConnected_         = false;
    bool staIpReady_           = false;
    int staRetryTicks_         = 0;
    int staImmediateRetries_   = 0;
    bool mdnsReady_            = false;
    int linkTicks_             = 0;
    std::string ethIp_         = "0.0.0.0";
    std::string apIp_          = "0.0.0.0";
    std::string staIp_         = "0.0.0.0";
    std::string mac_           = "00:00:00:00:00:00";
    std::string hostname_      = "stamp4x-hub";
    std::string defaultApSsid_ = "M5-P4X-Hub";
    std::string activeApSsid_  = "M5-P4X-Hub";
    std::string activeApPass_;
    std::string activeStaSsid_;
    std::string activeStaPass_;
    std::string staError_;
    std::string coprocessor_ = "none";
    std::string wifiError_;
};

class DiscoveryService {
public:
    void start(NetworkManager* network);
    void announce();

private:
    void task();
    static void taskEntry(void* arg);
    NetworkManager* network_ = nullptr;
};

}  // namespace hub
