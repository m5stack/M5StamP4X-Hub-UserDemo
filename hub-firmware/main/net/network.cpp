#include "network.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <netinet/in.h>
#include <sys/socket.h>
#include <vector>

#include "board/pinmap.hpp"
#include "core/config_store.hpp"
#include "esp_eth_phy_ip101_compat.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"
#include "mdns.h"
#include "sdkconfig.h"

#if CONFIG_HUB_NET_WIFI_HOSTED
#include "esp_hosted.h"
#include "esp_wifi.h"
#endif

namespace hub {
namespace {
constexpr const char* TAG = "net";

std::string formatIp(const esp_ip4_addr_t& address)
{
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), IPSTR, IP2STR(&address));
    return buffer;
}
}  // namespace

esp_err_t NetworkManager::start(Board* board, ConfigStore* config)
{
    board_         = board;
    config_        = config;
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_BASE);
    char macText[18];
    std::snprintf(macText, sizeof(macText), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
                  mac[5]);
    mac_ = macText;
    char host[32];
    std::snprintf(host, sizeof(host), "stamp4x-hub-%02x%02x", mac[4], mac[5]);
    hostname_ = host;
    char ssid[32];
    std::snprintf(ssid, sizeof(ssid), "M5-P4X-Hub-%02X%02X", mac[4], mac[5]);
    defaultApSsid_ = ssid;
    activeApSsid_  = ssid;

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &NetworkManager::ethHandler, this);
    esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, &NetworkManager::ipHandler, this);
#if CONFIG_HUB_NET_WIFI_HOSTED
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &NetworkManager::wifiHandler, this);
#endif
    startEthernet();
#if CONFIG_HUB_NET_WIFI_HOSTED
    xTaskCreate(wifiEntry, "wifi_init", 12288, this, 5, nullptr);
#else
    wifiError_ = "构建未启用无线";
#endif
    return ESP_OK;
}

void NetworkManager::startEthernet()
{
    eth_mac_config_t macConfig               = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phyConfig               = ETH_PHY_DEFAULT_CONFIG();
    phyConfig.phy_addr                       = kEthPhyAddr;
    phyConfig.reset_gpio_num                 = kEthPhyReset;
    eth_esp32_emac_config_t emac             = {};
    emac.smi_gpio.mdc_num                    = kEthMdc;
    emac.smi_gpio.mdio_num                   = kEthMdio;
    emac.interface                           = EMAC_DATA_INTERFACE_RMII;
    emac.clock_config.rmii.clock_mode        = EMAC_CLK_EXT_IN;
    emac.clock_config.rmii.clock_gpio        = kEthClock;
    emac.dma_burst_len                       = ETH_DMA_BURST_LEN_32;
    emac.emac_dataif_gpio.rmii.tx_en_num     = kEthTxEn;
    emac.emac_dataif_gpio.rmii.txd0_num      = kEthTxd0;
    emac.emac_dataif_gpio.rmii.txd1_num      = kEthTxd1;
    emac.emac_dataif_gpio.rmii.crs_dv_num    = kEthRxdv;
    emac.emac_dataif_gpio.rmii.rxd0_num      = kEthRxd0;
    emac.emac_dataif_gpio.rmii.rxd1_num      = kEthRxd1;
    emac.clock_config_out_in.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac.clock_config_out_in.rmii.clock_gpio = -1;
    esp_eth_mac_t* mac                       = esp_eth_mac_new_esp32(&emac, &macConfig);
    esp_eth_phy_t* phy                       = esp_eth_phy_new_ip101(&phyConfig);
    if (mac == nullptr || phy == nullptr) {
        ESP_LOGE(TAG, "Ethernet driver allocation failed");
        if (mac != nullptr) mac->del(mac);
        if (phy != nullptr) phy->del(phy);
        return;
    }
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    if (esp_eth_driver_install(&config, &ethHandle_) != ESP_OK) {
        mac->del(mac);
        phy->del(phy);
        return;
    }
    esp_netif_config_t netifConfig   = ESP_NETIF_DEFAULT_ETH();
    ethNetif_                        = esp_netif_new(&netifConfig);
    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(ethHandle_);
    if (ethNetif_ == nullptr || glue == nullptr || esp_netif_attach(ethNetif_, glue) != ESP_OK ||
        esp_eth_start(ethHandle_) != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet start failed");
        return;
    }
    ESP_LOGI(TAG, "Ethernet started");
}

void NetworkManager::wifiEntry(void* arg)
{
    static_cast<NetworkManager*>(arg)->initWifi();
    vTaskDelete(nullptr);
}

void NetworkManager::initWifi()
{
#if CONFIG_HUB_NET_WIFI_HOSTED
    {
        std::lock_guard<std::mutex> opLock(wifiOpMutex_);
        apNetif_  = esp_netif_create_default_wifi_ap();
        staNetif_ = esp_netif_create_default_wifi_sta();
        if (staNetif_ != nullptr) esp_netif_set_hostname(staNetif_, hostname_.c_str());

        wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
        esp_err_t err           = esp_wifi_init(&init);
        if (err != ESP_OK) {
            std::lock_guard<std::mutex> lock(mutex_);
            wifiError_ = err == ESP_FAIL ? "coprocessor not detected" : esp_err_to_name(err);
            ESP_LOGW(TAG, "Wi-Fi unavailable: %s", wifiError_.c_str());
            return;
        }
        esp_wifi_set_storage(WIFI_STORAGE_RAM);

        uint32_t chip = 0;
        char name[16] = {};
        if (esp_hosted_get_cp_info(&chip, name, sizeof(name)) == 0 && name[0] != '\0') {
            std::lock_guard<std::mutex> lock(mutex_);
            coprocessor_ = name;
        } else {
            std::lock_guard<std::mutex> lock(mutex_);
            coprocessor_ = "esp32c6";
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            wifiInited_ = true;
            wifiError_.clear();
        }
        startCaptiveDns();
    }
    applyWifi(nullptr);
#endif
}

esp_err_t NetworkManager::applyWifi(std::string* error)
{
#if !CONFIG_HUB_NET_WIFI_HOSTED
    if (error != nullptr) *error = "当前固件未启用无线支持";
    return ESP_ERR_NOT_SUPPORTED;
#else
    std::lock_guard<std::mutex> opLock(wifiOpMutex_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!wifiInited_) {
            if (!wifiError_.empty()) {
                if (error != nullptr) *error = wifiError_;
                return ESP_FAIL;
            }
            // Still booting wifi_init task; it will call applyWifi() once ready.
            return ESP_OK;
        }
    }

    const HubConfig cfg       = config_ != nullptr ? config_->get() : defaultConfig();
    const bool wantAp         = cfg.apEnabled;
    const bool wantSta        = cfg.staEnabled && !cfg.staSsid.empty();
    const std::string apSsid  = cfg.apSsid.empty() ? defaultApSsid_ : cfg.apSsid;
    const std::string apPass  = cfg.apPassword;
    const int apChan          = std::clamp(cfg.apChannel, 1, 13);
    const std::string staSsid = cfg.staSsid;
    const std::string staPass = cfg.staPassword;

    if (!wantAp && !wantSta) {
        if (wifiStarted_) {
            esp_wifi_disconnect();
            esp_wifi_stop();
            wifiStarted_ = false;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            apEnabled_    = false;
            apReady_      = false;
            apIp_         = "0.0.0.0";
            staEnabled_   = false;
            staConnected_ = false;
            staIpReady_   = false;
            staIp_        = "0.0.0.0";
            staError_.clear();
        }
        ESP_LOGI(TAG, "Wi-Fi disabled (AP=off, STA=off)");
        setLed();
        return ESP_OK;
    }

    const wifi_mode_t targetMode = (wantAp && wantSta) ? WIFI_MODE_APSTA : (wantAp ? WIFI_MODE_AP : WIFI_MODE_STA);

    bool apUnchanged = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        apUnchanged = wifiStarted_ && apReady_ && wantAp && activeApSsid_ == apSsid && activeApPass_ == apPass &&
                      apChannel_ == apChan;
    }

    // If AP is currently running with identical settings, keep it alive so clients on 192.168.4.1 stay connected!
    if (!apUnchanged && wifiStarted_) {
        esp_wifi_disconnect();
        esp_wifi_stop();
        wifiStarted_ = false;
    }

    esp_err_t err = esp_wifi_set_mode(targetMode);
    if (err != ESP_OK) {
        if (error != nullptr) *error = esp_err_to_name(err);
        return err;
    }

    if (wantAp && !apUnchanged) {
        wifi_config_t apCfg = {};
        std::strncpy(reinterpret_cast<char*>(apCfg.ap.ssid), apSsid.c_str(), sizeof(apCfg.ap.ssid) - 1);
        apCfg.ap.ssid_len       = static_cast<uint8_t>(std::strlen(reinterpret_cast<char*>(apCfg.ap.ssid)));
        apCfg.ap.channel        = static_cast<uint8_t>(apChan);
        apCfg.ap.max_connection = 4;
        if (apPass.size() >= 8) {
            std::strncpy(reinterpret_cast<char*>(apCfg.ap.password), apPass.c_str(), sizeof(apCfg.ap.password) - 1);
            apCfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
        } else {
            apCfg.ap.authmode = WIFI_AUTH_OPEN;
        }
        apCfg.ap.pmf_cfg.required = false;
        err                       = esp_wifi_set_config(WIFI_IF_AP, &apCfg);
        if (err != ESP_OK) {
            if (error != nullptr) *error = esp_err_to_name(err);
            return err;
        }
    }

    if (wantSta) {
        if (wifiStarted_) esp_wifi_disconnect();
        wifi_config_t staCfg = {};
        std::strncpy(reinterpret_cast<char*>(staCfg.sta.ssid), staSsid.c_str(), sizeof(staCfg.sta.ssid) - 1);
        std::strncpy(reinterpret_cast<char*>(staCfg.sta.password), staPass.c_str(), sizeof(staCfg.sta.password) - 1);
        staCfg.sta.threshold.authmode = staPass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
        staCfg.sta.pmf_cfg.capable    = true;
        staCfg.sta.pmf_cfg.required   = false;
        err                           = esp_wifi_set_config(WIFI_IF_STA, &staCfg);
        if (err != ESP_OK) {
            if (error != nullptr) *error = esp_err_to_name(err);
            return err;
        }
    }

    if (!wifiStarted_) {
        err = esp_wifi_start();
        if (err != ESP_OK) {
            std::lock_guard<std::mutex> lock(mutex_);
            wifiError_ = esp_err_to_name(err);
            if (error != nullptr) *error = wifiError_;
            return err;
        }
        wifiStarted_ = true;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        apEnabled_           = wantAp;
        apReady_             = wantAp;
        apSecure_            = apPass.size() >= 8;
        apChannel_           = apChan;
        apIp_                = wantAp ? "192.168.4.1" : "0.0.0.0";
        activeApSsid_        = apSsid;
        activeApPass_        = apPass;
        staEnabled_          = wantSta;
        activeStaSsid_       = staSsid;
        activeStaPass_       = staPass;
        staImmediateRetries_ = 0;
        staRetryTicks_       = 0;
        if (!wantSta) {
            staConnected_ = false;
            staIpReady_   = false;
            staIp_        = "0.0.0.0";
            staError_.clear();
        } else {
            staError_.clear();
        }
        wifiError_.clear();
    }

    if (wantSta) {
        esp_wifi_connect();
    }
    if (wantAp) {
        ensureMdns();
        ESP_LOGI(TAG, "Wi-Fi AP '%s' ch=%d auth=%s ip=192.168.4.1", apSsid.c_str(), apChan,
                 apPass.size() >= 8 ? "WPA2" : "OPEN");
    }
    setLed();
    return ESP_OK;
#endif
}

esp_err_t NetworkManager::scanWifi(Json& networksOut, std::string* error)
{
    networksOut = Json::array();
#if !CONFIG_HUB_NET_WIFI_HOSTED
    if (error != nullptr) *error = "当前固件未启用无线支持";
    return ESP_ERR_NOT_SUPPORTED;
#else
    std::lock_guard<std::mutex> opLock(wifiOpMutex_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!wifiInited_) {
            if (error != nullptr) *error = wifiError_.empty() ? "无线模块尚未初始化完成" : wifiError_;
            return ESP_FAIL;
        }
    }

    scanning_.store(true);
    wifi_mode_t prevMode  = WIFI_MODE_NULL;
    const bool wasStarted = wifiStarted_;
    if (wasStarted) {
        esp_wifi_get_mode(&prevMode);
        if (prevMode == WIFI_MODE_AP) {
            esp_wifi_set_mode(WIFI_MODE_APSTA);
        }
    } else {
        esp_wifi_set_mode(WIFI_MODE_STA);
        if (esp_wifi_start() != ESP_OK) {
            scanning_.store(false);
            if (error != nullptr) *error = "启动 Wi-Fi 扫描失败";
            return ESP_FAIL;
        }
        wifiStarted_ = true;
    }

    wifi_scan_config_t scanCfg = {};
    scanCfg.show_hidden        = false;
    const esp_err_t scanErr    = esp_wifi_scan_start(&scanCfg, true);
    if (scanErr == ESP_OK) {
        uint16_t count = 24;
        std::vector<wifi_ap_record_t> records(count);
        if (esp_wifi_scan_get_ap_records(&count, records.data()) == ESP_OK) {
            // Deduplicate by SSID keeping strongest RSSI
            struct Entry {
                std::string ssid;
                int rssi;
                int channel;
                bool secure;
            };
            std::map<std::string, Entry> best;
            for (uint16_t i = 0; i < count; ++i) {
                std::string ssid(reinterpret_cast<const char*>(records[i].ssid));
                if (ssid.empty()) continue;
                auto it = best.find(ssid);
                if (it == best.end() || records[i].rssi > it->second.rssi) {
                    best[ssid] =
                        Entry{ssid, records[i].rssi, records[i].primary, records[i].authmode != WIFI_AUTH_OPEN};
                }
            }
            std::vector<Entry> sorted;
            sorted.reserve(best.size());
            for (auto& kv : best) sorted.push_back(std::move(kv.second));
            std::sort(sorted.begin(), sorted.end(), [](const Entry& a, const Entry& b) { return a.rssi > b.rssi; });
            for (const Entry& e : sorted) {
                Json item       = Json::object();
                item["ssid"]    = Json::string(e.ssid);
                item["rssi"]    = Json::number(e.rssi);
                item["channel"] = Json::number(e.channel);
                item["secure"]  = Json::boolean(e.secure);
                networksOut.push(std::move(item));
            }
        }
    }

    if (!wasStarted) {
        esp_wifi_stop();
        wifiStarted_ = false;
    } else if (prevMode == WIFI_MODE_AP) {
        esp_wifi_set_mode(WIFI_MODE_AP);
    }
    scanning_.store(false);

    if (scanErr != ESP_OK) {
        if (error != nullptr) *error = std::string("扫描失败: ") + esp_err_to_name(scanErr);
        return scanErr;
    }
    return ESP_OK;
#endif
}

void NetworkManager::startCaptiveDns()
{
    static bool started = false;
    if (started) return;
    started = true;
    xTaskCreate(
        [](void* arg) {
            auto* self   = static_cast<NetworkManager*>(arg);
            const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (fd < 0) {
                vTaskDelete(nullptr);
                return;
            }
            sockaddr_in local     = {};
            local.sin_family      = AF_INET;
            local.sin_port        = htons(53);
            local.sin_addr.s_addr = inet_addr("192.168.4.1");
            if (bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
                ESP_LOGW(TAG, "captive DNS bind failed");
                vTaskDelete(nullptr);
                return;
            }
            uint8_t packet[512];
            while (true) {
                sockaddr_in from  = {};
                socklen_t fromLen = sizeof(from);
                const int count = recvfrom(fd, packet, sizeof(packet), 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (count < 12) continue;
                bool active = false;
                {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    active = self->apReady_;
                }
                if (!active) continue;
                size_t offset = 12;
                while (offset < static_cast<size_t>(count) && packet[offset] != 0) {
                    offset += static_cast<size_t>(packet[offset]) + 1;
                }
                if (offset + 5 > static_cast<size_t>(count)) continue;
                offset += 5;
                uint8_t response[512];
                if (offset + 16 > sizeof(response)) continue;
                std::memcpy(response, packet, offset);
                response[2]        = 0x84;
                response[3]        = 0x00;
                response[6]        = 0;
                response[7]        = 1;
                response[8]        = 0;
                response[9]        = 0;
                response[10]       = 0;
                response[11]       = 0;
                response[offset++] = 0xC0;
                response[offset++] = 0x0C;
                response[offset++] = 0x00;
                response[offset++] = 0x01;
                response[offset++] = 0x00;
                response[offset++] = 0x01;
                response[offset++] = 0x00;
                response[offset++] = 0x00;
                response[offset++] = 0x00;
                response[offset++] = 30;
                response[offset++] = 0x00;
                response[offset++] = 0x04;
                response[offset++] = 192;
                response[offset++] = 168;
                response[offset++] = 4;
                response[offset++] = 1;
                sendto(fd, response, offset, 0, reinterpret_cast<sockaddr*>(&from), fromLen);
            }
        },
        "captive_dns", 4096, this, 3, nullptr);
}

void NetworkManager::ethHandler(void* arg, esp_event_base_t, int32_t id, void*)
{
    auto* self = static_cast<NetworkManager*>(arg);
    std::lock_guard<std::mutex> lock(self->mutex_);
    if (id == ETHERNET_EVENT_CONNECTED) {
        self->ethLink_   = true;
        self->linkTicks_ = 0;
        ESP_LOGI(TAG, "Ethernet link up");
    } else if (id == ETHERNET_EVENT_DISCONNECTED) {
        self->ethLink_    = false;
        self->ethIpReady_ = false;
        self->linkLocal_  = false;
        self->ethIp_      = "0.0.0.0";
        if (self->ethNetif_ != nullptr) esp_netif_dhcpc_start(self->ethNetif_);
    }
    self->setLed();
}

void NetworkManager::wifiHandler(void* arg, esp_event_base_t, int32_t id, void* data)
{
#if CONFIG_HUB_NET_WIFI_HOSTED
    auto* self = static_cast<NetworkManager*>(arg);
    if (id == WIFI_EVENT_STA_CONNECTED) {
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->staConnected_        = true;
        self->staImmediateRetries_ = 0;
        self->staError_.clear();
        ESP_LOGI(TAG, "Wi-Fi STA associated with '%s'", self->activeStaSsid_.c_str());
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        bool retryNow = false;
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->staConnected_ = false;
            self->staIpReady_   = false;
            self->staIp_        = "0.0.0.0";
            if (self->staEnabled_ && !self->scanning_.load()) {
                if (data != nullptr) {
                    const auto* disc = static_cast<wifi_event_sta_disconnected_t*>(data);
                    if (disc->reason == WIFI_REASON_AUTH_FAIL || disc->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                        disc->reason == WIFI_REASON_HANDSHAKE_TIMEOUT) {
                        self->staError_ = "Wi-Fi 密码错误或握手失败";
                    } else if (disc->reason == WIFI_REASON_NO_AP_FOUND) {
                        self->staError_ = "未找到目标 Wi-Fi 热点";
                    } else {
                        self->staError_ = "Wi-Fi 连接已断开";
                    }
                }
                // Limit immediate reconnect to 1 attempt so AP channel does not thrash when STA fails.
                if (self->staImmediateRetries_ < 1) {
                    self->staImmediateRetries_++;
                    retryNow = true;
                }
            }
        }
        if (retryNow) esp_wifi_connect();
        self->setLed();
    }
#else
    (void)arg;
    (void)id;
    (void)data;
#endif
}

void NetworkManager::ipHandler(void* arg, esp_event_base_t, int32_t id, void* data)
{
    auto* self = static_cast<NetworkManager*>(arg);
    if (id == IP_EVENT_ETH_GOT_IP && data != nullptr) {
        const auto* event = static_cast<ip_event_got_ip_t*>(data);
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->ethIp_      = formatIp(event->ip_info.ip);
        self->ethIpReady_ = true;
        self->linkLocal_  = false;
        self->ensureMdns();
        ESP_LOGI(TAG, "HUB_NET_READY transport=ethernet ip=%s url=http://%s", self->ethIp_.c_str(),
                 self->ethIp_.c_str());
        std::printf("HUB_NET_READY mac=%s eth=%s sta=%s ap=%s mdns=%s.local url=%s\n", self->mac_.c_str(),
                    self->ethIp_.c_str(), self->staIpReady_ ? self->staIp_.c_str() : "-",
                    self->apReady_ ? "192.168.4.1" : "-", self->hostname_.c_str(), self->primaryUrlUnlocked().c_str());
    } else if (id == IP_EVENT_STA_GOT_IP && data != nullptr) {
        const auto* event = static_cast<ip_event_got_ip_t*>(data);
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->staIp_        = formatIp(event->ip_info.ip);
        self->staIpReady_   = true;
        self->staConnected_ = true;
        self->staError_.clear();
        self->ensureMdns();
        ESP_LOGI(TAG, "HUB_NET_READY transport=wifi_sta ip=%s url=http://%s", self->staIp_.c_str(),
                 self->staIp_.c_str());
    } else if (id == IP_EVENT_STA_LOST_IP) {
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->staIpReady_ = false;
        self->staIp_      = "0.0.0.0";
    } else if (id == IP_EVENT_ASSIGNED_IP_TO_CLIENT) {
        ESP_LOGI(TAG, "AP client joined");
    }
    self->setLed();
}

void NetworkManager::maybeLinkLocal()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ethLink_ || ethIpReady_ || ethNetif_ == nullptr) {
        linkTicks_ = 0;
        return;
    }
    if (++linkTicks_ < 8) return;
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_ETH);
    esp_netif_ip_info_t info = {};
    IP4_ADDR(&info.ip, 169, 254, mac[4] == 0 ? 1 : mac[4], mac[5] == 0 ? 1 : mac[5]);
    IP4_ADDR(&info.netmask, 255, 255, 0, 0);
    info.gw = info.ip;
    esp_netif_dhcpc_stop(ethNetif_);
    if (esp_netif_set_ip_info(ethNetif_, &info) == ESP_OK) {
        ethIp_      = formatIp(info.ip);
        ethIpReady_ = true;
        linkLocal_  = true;
        ensureMdns();
        ESP_LOGW(TAG, "DHCP timeout, link-local %s", ethIp_.c_str());
        std::printf("HUB_NET_READY mac=%s eth=%s sta=%s ap=%s mdns=%s.local url=%s\n", mac_.c_str(), ethIp_.c_str(),
                    staIpReady_ ? staIp_.c_str() : "-", apReady_ ? "192.168.4.1" : "-", hostname_.c_str(),
                    primaryUrlUnlocked().c_str());
    }
}

void NetworkManager::ensureMdns()
{
    if (mdnsReady_) return;
    if (mdns_init() != ESP_OK) return;
    mdns_hostname_set(hostname_.c_str());
    mdns_instance_name_set("M5StamP4X Hub");
    mdns_service_add("M5StamP4X Hub", "_http", "_tcp", 80, nullptr, 0);
    mdns_service_add("M5StamP4X Hub", "_m5hub", "_tcp", 80, nullptr, 0);
    mdnsReady_ = true;
}

void NetworkManager::setLed()
{
    if (board_ == nullptr || !board_->ledAuto()) return;
    if (ethIpReady_ || staIpReady_)
        board_->setStatusLed(0, 0, 40);
    else if (apReady_)
        board_->setStatusLed(0, 40, 0);
    else if (ethLink_)
        board_->setStatusLed(40, 30, 0);
    else
        board_->setStatusLed(0, 0, 0);
}

Json NetworkManager::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    Json json           = Json::object();
    json["mac"]         = Json::string(mac_);
    json["hostname"]    = Json::string(hostname_);
    json["mdns"]        = Json::string(hostname_ + ".local");
    json["primary_url"] = Json::string(primaryUrlUnlocked());
    json["coprocessor"] = Json::string(coprocessor_);
    json["wifi_error"]  = Json::string(wifiError_);
    Json transports     = Json::array();

    Json eth          = Json::object();
    eth["name"]       = Json::string("ethernet");
    eth["link"]       = Json::boolean(ethLink_);
    eth["ip"]         = Json::string(ethIp_);
    eth["link_local"] = Json::boolean(linkLocal_);
    transports.push(std::move(eth));

    Json sta         = Json::object();
    sta["name"]      = Json::string("wifi_sta");
    sta["enabled"]   = Json::boolean(staEnabled_);
    sta["connected"] = Json::boolean(staConnected_);
    sta["ssid"]      = Json::string(activeStaSsid_);
    sta["ip"]        = Json::string(staIpReady_ ? staIp_ : "0.0.0.0");
    if (!staError_.empty()) sta["error"] = Json::string(staError_);
    transports.push(std::move(sta));

    Json ap            = Json::object();
    ap["name"]         = Json::string("wifi_ap");
    ap["enabled"]      = Json::boolean(apEnabled_);
    ap["started"]      = Json::boolean(apReady_);
    ap["ssid"]         = Json::string(activeApSsid_);
    ap["default_ssid"] = Json::string(defaultApSsid_);
    ap["secure"]       = Json::boolean(apSecure_);
    ap["channel"]      = Json::number(apChannel_);
    ap["ip"]           = Json::string(apReady_ ? apIp_ : "0.0.0.0");
    transports.push(std::move(ap));

    json["transports"] = std::move(transports);
    return json;
}

std::string NetworkManager::hostname() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return hostname_;
}

std::string NetworkManager::mac() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return mac_;
}

std::string NetworkManager::primaryUrlUnlocked() const
{
    if (ethIpReady_ && !linkLocal_) return "http://" + ethIp_;
    if (staIpReady_) return "http://" + staIp_;
    if (ethIpReady_) return "http://" + ethIp_;
    if (apReady_) return "http://192.168.4.1";
    return "http://0.0.0.0";
}

std::string NetworkManager::primaryUrl() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return primaryUrlUnlocked();
}

void NetworkManager::announce()
{
    maybeLinkLocal();
#if CONFIG_HUB_NET_WIFI_HOSTED
    bool needStaReconnect = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (wifiInited_ && wifiStarted_ && staEnabled_ && !staConnected_ && !scanning_.load()) {
            // Calm reconnect every ~15s (announce is called every 5s) so AP stays responsive
            if (++staRetryTicks_ >= 3) {
                staRetryTicks_   = 0;
                needStaReconnect = true;
            }
        } else {
            staRetryTicks_ = 0;
        }
    }
    if (needStaReconnect) {
        esp_wifi_connect();
    }
#endif
    std::lock_guard<std::mutex> lock(mutex_);
    if (ethIpReady_ || staIpReady_ || apReady_) {
        std::printf("HUB_NET_READY mac=%s eth=%s sta=%s ap=%s mdns=%s.local url=%s\n", mac_.c_str(), ethIp_.c_str(),
                    staIpReady_ ? staIp_.c_str() : "-", apReady_ ? "192.168.4.1" : "-", hostname_.c_str(),
                    primaryUrlUnlocked().c_str());
    }
}

void DiscoveryService::start(NetworkManager* network)
{
    network_ = network;
    xTaskCreate(taskEntry, "discover", 4096, this, 3, nullptr);
}

void DiscoveryService::taskEntry(void* arg)
{
    static_cast<DiscoveryService*>(arg)->task();
}

void DiscoveryService::task()
{
    const int socketFd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socketFd >= 0) {
        int reuse = 1;
        setsockopt(socketFd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        int broadcast = 1;
        setsockopt(socketFd, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast));
        sockaddr_in address     = {};
        address.sin_family      = AF_INET;
        address.sin_port        = htons(3232);
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        bind(socketFd, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        struct timeval timeout = {.tv_sec = 1, .tv_usec = 0};
        setsockopt(socketFd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    }
    int ticks         = 0;
    int announceTicks = 0;
    while (true) {
        if (socketFd >= 0) {
            char buffer[64]  = {};
            sockaddr_in from = {};
            socklen_t length = sizeof(from);
            const int count =
                recvfrom(socketFd, buffer, sizeof(buffer) - 1, 0, reinterpret_cast<sockaddr*>(&from), &length);
            const bool query = count >= 6 && std::strncmp(buffer, "M5HUB?", 6) == 0;
            if (query || (++ticks % 10) == 0) {
                Json payload           = network_->status();
                payload["product"]     = Json::string("M5StamP4X Hub");
                payload["sku"]         = Json::string("C163");
                const std::string text = payload.dump();
                sockaddr_in dest       = from;
                dest.sin_port          = htons(3232);
                if (!query) {
                    dest.sin_addr.s_addr = htonl(INADDR_BROADCAST);
                }
                sendto(socketFd, text.data(), text.size(), 0, reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
            }
        }
        if ((++announceTicks % 5) == 0) network_->announce();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

}  // namespace hub
