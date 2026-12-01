#include "board/board.hpp"
#include "core/api.hpp"
#include "core/config_store.hpp"
#include "core/event_bus.hpp"
#include "core/port_engine.hpp"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_iris.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net/network.hpp"
#include "nvs_flash.h"
#include "system/auth.hpp"
#include "system/power.hpp"
#include "system/usb_storage.hpp"
#include "web/web_server.hpp"

namespace {
constexpr const char* TAG = "hub";
hub::Board gBoard;
hub::ConfigStore gConfig;
hub::EventBus gEvents;
hub::PortEngine gPorts;
hub::NetworkManager gNetwork;
hub::DiscoveryService gDiscovery;
hub::PowerMonitor gPower;
hub::AuthService gAuth;
hub::UsbStorage gUsb;
hub::WebServer gWeb;
hub::Services gServices;
}  // namespace

extern "C" void app_main(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_iris_start());
    ESP_LOGI(TAG, "M5StamP4X Hub factory firmware");
    if (gBoard.init() != ESP_OK) ESP_LOGE(TAG, "board init failed: %s", gBoard.health().c_str());
    ESP_ERROR_CHECK(gConfig.init());
    if (gConfig.get().apiToken.empty()) {
        hub::Json patch    = hub::Json::object();
        patch["api_token"] = hub::Json::string(hub::AuthService::generateApiToken());
        gConfig.update(patch, nullptr);
    }
    gAuth.setStored(gConfig.get().password);
    gAuth.setApiToken(gConfig.get().apiToken);
    gPower.start(gBoard.systemBus());
    gServices.board   = &gBoard;
    gServices.config  = &gConfig;
    gServices.ports   = &gPorts;
    gServices.network = &gNetwork;
    gServices.power   = &gPower;
    gServices.auth    = &gAuth;
    gServices.usb     = &gUsb;
    gUsb.init(&gBoard, &gConfig, &gPorts, &gPower);
    ESP_ERROR_CHECK(gNetwork.start(&gBoard, &gConfig));
    gPorts.init(&gBoard, &gConfig, &gEvents);
    ESP_ERROR_CHECK(gWeb.start(&gServices, &gEvents));
    gDiscovery.start(&gNetwork);
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "HUB_FIRMWARE_READY web=:80 api=/api/v1 ws=/ws");
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (gPower.ready()) gEvents.publish("power", gPower.status());
    }
}
