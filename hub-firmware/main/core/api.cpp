#include "api.hpp"

#include <cstdio>

#include "devices/util.hpp"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hub/device_catalog.hpp"

namespace hub {
namespace {

bool isPortControlMethod(const std::string& method)
{
    return method == "ports.get" || method == "ports.state" || method == "ports.get_one" || method == "ports.set" ||
           method == "ports.action" || method == "ports.power_off_all";
}

bool privileged(const std::string& method, bool openPortApi)
{
    if (method == "system.info" || method == "auth.login" || method == "network.get" || method == "devices.catalog") {
        return false;
    }
    if (openPortApi && isPortControlMethod(method)) {
        return false;
    }
    return true;
}

ApiResult ok(Json body)
{
    ApiResult result;
    body["ok"]  = Json::boolean(true);
    result.body = std::move(body);
    return result;
}

ApiResult fail(int code, const std::string& message)
{
    ApiResult result;
    result.code          = code;
    result.body["ok"]    = Json::boolean(false);
    result.body["code"]  = Json::number(code);
    result.body["error"] = Json::string(message);
    return result;
}

bool touchesWifi(const Json& params)
{
    return params.find("ap_enabled") != nullptr || params.find("ap_ssid") != nullptr ||
           params.find("ap_password") != nullptr || params.find("ap_channel") != nullptr ||
           params.find("sta_enabled") != nullptr || params.find("sta_ssid") != nullptr ||
           params.find("sta_password") != nullptr;
}

}  // namespace

ApiResult invokeApi(Services& services, const std::string& method, const Json& params, const std::string& token)
{
    const HubConfig currentCfg = services.config != nullptr ? services.config->get() : defaultConfig();
    if (services.auth != nullptr) {
        services.auth->setStored(currentCfg.password);
        services.auth->setApiToken(currentCfg.apiToken);
    }
    if (privileged(method, currentCfg.openPortApi) && services.auth != nullptr && !services.auth->allows(token)) {
        return fail(401, "需要登录或提供有效的 API Token");
    }
    if (method == "auth.change") {
        if (services.auth->login(params["current"].asString()).empty()) return fail(401, "当前密码不正确");
        const std::string password = params["password"].asString();
        if (password.size() < 6) return fail(400, "密码至少 6 位");
        Json patch        = Json::object();
        patch["password"] = Json::string(AuthService::hash(password));
        std::string error;
        if (services.config->update(patch, &error) != ESP_OK) return fail(400, error.empty() ? "保存失败" : error);
        services.auth->setStored(services.config->get().password);
        services.auth->clearSessions();
        Json body     = Json::object();
        body["token"] = Json::string(services.auth->newSession());
        return ok(std::move(body));
    }
    if (method == "auth.login") {
        const std::string issued = services.auth->login(params["password"].asString());
        if (issued.empty()) return fail(401, "密码不正确");
        Json body     = Json::object();
        body["token"] = Json::string(issued);
        return ok(std::move(body));
    }
    if (method == "auth.token.get") {
        HubConfig cfg = services.config->get();
        if (cfg.apiToken.empty()) {
            Json patch         = Json::object();
            patch["api_token"] = Json::string(AuthService::generateApiToken());
            std::string error;
            services.config->update(patch, &error);
            cfg = services.config->get();
            services.auth->setApiToken(cfg.apiToken);
        }
        Json body             = Json::object();
        body["api_token"]     = Json::string(cfg.apiToken);
        body["open_port_api"] = Json::boolean(cfg.openPortApi);
        return ok(std::move(body));
    }
    if (method == "auth.token.rotate") {
        Json patch = Json::object();
        if (params["rotate"].asBool(true)) {
            patch["api_token"] = Json::string(AuthService::generateApiToken());
        }
        if (params.find("open_port_api") != nullptr) {
            patch["open_port_api"] = Json::boolean(params["open_port_api"].asBool(false));
        }
        std::string error;
        if (services.config->update(patch, &error) != ESP_OK) return fail(400, error.empty() ? "保存失败" : error);
        const HubConfig cfg = services.config->get();
        services.auth->setApiToken(cfg.apiToken);
        Json body             = Json::object();
        body["api_token"]     = Json::string(cfg.apiToken);
        body["open_port_api"] = Json::boolean(cfg.openPortApi);
        return ok(std::move(body));
    }
    if (method == "system.info") {
        const esp_app_desc_t* app = esp_app_get_description();
        esp_chip_info_t chip      = {};
        esp_chip_info(&chip);
        Json body                = Json::object();
        body["product"]          = Json::string("M5StamP4X Hub");
        body["sku"]              = Json::string("C163");
        body["firmware"]         = Json::string(app->version);
        body["built"]            = Json::string(std::string(app->date) + " " + app->time);
        body["idf"]              = Json::string(app->idf_ver);
        body["chip_revision"]    = Json::number(chip.revision);
        body["reset_reason"]     = Json::number(static_cast<int>(esp_reset_reason()));
        body["uptime_s"]         = Json::number(static_cast<int>(esp_timer_get_time() / 1000000));
        body["heap_free"]        = Json::number(static_cast<int>(esp_get_free_heap_size()));
        body["psram_free"]       = Json::number(static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
        body["health"]           = Json::string(services.board->health());
        body["ioe_version"]      = Json::number(services.board->ioeVersion());
        body["pmic_hw"]          = Json::number(services.board->pmicHw());
        body["pmic_fw"]          = Json::number(services.board->pmicFw());
        body["password_default"] = Json::boolean(services.auth->usingDefault());
        body["open_port_api"]    = Json::boolean(currentCfg.openPortApi);
        Json led                 = Json::object();
        led["auto"]              = Json::boolean(services.board->ledAuto());
        led["r"]                 = Json::number(services.board->ledR());
        led["g"]                 = Json::number(services.board->ledG());
        led["b"]                 = Json::number(services.board->ledB());
        char ledHex[8];
        std::snprintf(ledHex, sizeof(ledHex), "#%02x%02x%02x", services.board->ledR() > 0 ? 255 : 0,
                      services.board->ledG() > 0 ? 255 : 0, services.board->ledB() > 0 ? 255 : 0);
        led["color"]        = Json::string(ledHex);
        body["led"]         = std::move(led);
        body["usb_enabled"] = Json::boolean(services.usb != nullptr && services.usb->enabled());
        body["usb_mounted"] = Json::boolean(services.usb != nullptr && services.usb->mounted());
        body["network"]     = services.network->status();
        return ok(std::move(body));
    }
    if (method == "system.led") {
        if (params["mode"].asString() == "auto" || params["auto"].asBool(false)) {
            services.board->setAutoLed();
            const Json net            = services.network->status();
            const std::string primary = net["primary_url"].asString();
            if (primary == "http://192.168.4.1")
                services.board->setStatusLed(0, 40, 0);
            else if (primary != "http://0.0.0.0")
                services.board->setStatusLed(0, 0, 40);
            else
                services.board->setStatusLed(40, 30, 0);
        } else {
            uint8_t r =
                params["r"].isBool() ? (params["r"].asBool() ? 255 : 0) : static_cast<uint8_t>(params["r"].asInt(0));
            uint8_t g =
                params["g"].isBool() ? (params["g"].asBool() ? 255 : 0) : static_cast<uint8_t>(params["g"].asInt(0));
            uint8_t b =
                params["b"].isBool() ? (params["b"].asBool() ? 255 : 0) : static_cast<uint8_t>(params["b"].asInt(0));
            if (params.find("color") != nullptr) {
                parseColor(params["color"].asString(), r, g, b);
            }
            services.board->setManualLed(r > 0 ? 255 : 0, g > 0 ? 255 : 0, b > 0 ? 255 : 0);
        }
        Json body    = Json::object();
        body["auto"] = Json::boolean(services.board->ledAuto());
        body["r"]    = Json::number(services.board->ledR());
        body["g"]    = Json::number(services.board->ledG());
        body["b"]    = Json::number(services.board->ledB());
        char ledHex[8];
        std::snprintf(ledHex, sizeof(ledHex), "#%02x%02x%02x", services.board->ledR() > 0 ? 255 : 0,
                      services.board->ledG() > 0 ? 255 : 0, services.board->ledB() > 0 ? 255 : 0);
        body["color"] = Json::string(ledHex);
        return ok(std::move(body));
    }
    if (method == "network.get") return ok(services.network->status());
    if (method == "network.scan") {
        Json list;
        std::string error;
        if (services.network->scanWifi(list, &error) != ESP_OK) {
            return fail(400, error.empty() ? "Wi-Fi 扫描失败" : error);
        }
        Json body        = Json::object();
        body["networks"] = std::move(list);
        return ok(std::move(body));
    }
    if (method == "devices.catalog") {
        Json body       = Json::object();
        body["devices"] = deviceCatalogJson();
        return ok(std::move(body));
    }
    if (method == "power.get") return ok(services.power->status());
    if (method == "ports.get" || method == "ports.state") {
        Json body      = Json::object();
        body["ports"]  = services.ports->state();
        body["config"] = configToJson(services.config->get());
        return ok(std::move(body));
    }
    if (method == "ports.get_one") {
        const int id = params["id"].asInt(-1);
        if (id < 0 || id >= 16) return fail(400, "端口号超出 0-15");
        Json body    = Json::object();
        body["port"] = services.ports->portState(id);
        return ok(std::move(body));
    }
    if (method == "config.get" || method == "config.export") {
        Json body      = Json::object();
        body["config"] = configToJson(services.config->get());
        return ok(std::move(body));
    }
    if (method == "config.update" || method == "network.set") {
        std::string error;
        if (services.config->update(params, &error) != ESP_OK) return fail(400, error.empty() ? "配置无效" : error);
        if (touchesWifi(params) && services.network != nullptr) {
            std::string wifiErr;
            if (services.network->applyWifi(&wifiErr) != ESP_OK && !wifiErr.empty()) {
                return fail(400, wifiErr);
            }
        }
        Json body       = configToJson(services.config->get());
        body["network"] = services.network->status();
        return ok(std::move(body));
    }
    if (method == "config.import") {
        std::string error;
        const std::string text = params["config"].isObject() ? params["config"].dump() : params["text"].asString();
        if (services.config->importText(text, &error) != ESP_OK) return fail(400, error.empty() ? "导入失败" : error);
        services.ports->applyAll(&error);
        if (services.network != nullptr) services.network->applyWifi(nullptr);
        return ok(configToJson(services.config->get()));
    }
    if (method == "ports.set") {
        const int id = params["id"].asInt(-1);
        if (id == 14 && params.find("mode") != nullptr && params["mode"].asString("off") != "off" &&
            services.usb != nullptr && services.usb->enabled()) {
            return fail(400, "USB-A 存储正在使用 G26/G27，请先关闭 USB-A 存储");
        }
        Json patch = params;
        // Persist output pin levels into settings when passed at top-level or action-like update
        std::string error;
        if (services.ports->setPort(patch, &error) != ESP_OK) return fail(400, error.empty() ? "端口配置失败" : error);
        Json body      = Json::object();
        body["ports"]  = services.ports->state();
        body["config"] = configToJson(services.config->get());
        return ok(std::move(body));
    }
    if (method == "usb.status") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        return ok(services.usb->status());
    }
    if (method == "usb.files") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        return ok(services.usb->listDir(params["path"].asString("")));
    }
    if (method == "usb.enable") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        std::string error;
        const bool en = params["enabled"].asBool(false);
        if (services.usb->setEnabled(en, &error) != ESP_OK) return fail(400, error.empty() ? "USB 控制失败" : error);
        return ok(services.usb->status());
    }
    if (method == "usb.log") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        std::string error;
        const bool en      = params["enabled"].asBool(false);
        const int interval = params["interval_s"].asInt(5);
        if (services.usb->setLogging(en, interval, &error) != ESP_OK)
            return fail(400, error.empty() ? "日志设置失败" : error);
        return ok(services.usb->status());
    }
    if (method == "usb.config.export") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        std::string error;
        if (services.usb->exportConfig(&error) != ESP_OK) return fail(400, error.empty() ? "导出到 U 盘失败" : error);
        return ok(services.usb->status());
    }
    if (method == "usb.config.import") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        std::string error;
        if (services.usb->importConfig(&error) != ESP_OK) return fail(400, error.empty() ? "从 U 盘导入失败" : error);
        return ok(services.usb->status());
    }
    if (method == "usb.ota") {
        if (services.usb == nullptr) return fail(400, "USB 存储未初始化");
        if (params["confirm"].asString() != "yes") return fail(400, "需要 confirm=yes");
        std::string error;
        if (services.usb->startOfflineOta(params["file"].asString("stamp4x_hub.bin"), &error) != ESP_OK) {
            return fail(400, error.empty() ? "U 盘 OTA 失败" : error);
        }
        Json body          = Json::object();
        body["restarting"] = Json::boolean(true);
        return ok(std::move(body));
    }
    if (method == "ports.power_off_all") {
        std::string error;
        if (services.ports->powerOffAll(&error) != ESP_OK) return fail(400, error.empty() ? "全部断电失败" : error);
        Json body     = Json::object();
        body["ports"] = services.ports->state();
        return ok(std::move(body));
    }
    if (method == "ports.action") {
        const int id  = params["id"].asInt(-1);
        Json response = Json::object();
        std::string error;
        if (services.ports->action(id, params, response, &error) != ESP_OK) {
            return fail(400, error.empty() ? "操作失败" : error);
        }
        // If gpio_out level was toggled via action, also sync level_a/level_b in NVS config so boot level matches!
        const HubConfig cfg = services.config->get();
        if (id >= 0 && id < 16 && cfg.ports[static_cast<size_t>(id)].mode == "gpio_out" &&
            response.find("level_a") != nullptr && response.find("level_b") != nullptr) {
            Json settings       = cfg.ports[static_cast<size_t>(id)].settings;
            settings["level_a"] = Json::boolean(response["level_a"].asInt(0) != 0);
            settings["level_b"] = Json::boolean(response["level_b"].asInt(0) != 0);
            Json pItem          = Json::object();
            pItem["id"]         = Json::number(id);
            pItem["settings"]   = std::move(settings);
            Json pArr           = Json::array();
            pArr.push(std::move(pItem));
            Json cPatch     = Json::object();
            cPatch["ports"] = std::move(pArr);
            services.config->update(cPatch, nullptr);
        }
        return ok(std::move(response));
    }
    if (method == "system.reboot") {
        if (params["confirm"].asString() != "yes") return fail(400, "需要 confirm=yes");
        xTaskCreate(
            [](void*) {
                vTaskDelay(pdMS_TO_TICKS(300));
                esp_restart();
            },
            "reboot", 2048, nullptr, 5, nullptr);
        Json body          = Json::object();
        body["restarting"] = Json::boolean(true);
        return ok(std::move(body));
    }
    if (method == "system.factory_reset") {
        if (params["confirm"].asString() != "yes") return fail(400, "需要 confirm=yes");
        services.config->factoryReset();
        xTaskCreate(
            [](void*) {
                vTaskDelay(pdMS_TO_TICKS(300));
                esp_restart();
            },
            "reset", 2048, nullptr, 5, nullptr);
        Json body     = Json::object();
        body["reset"] = Json::boolean(true);
        return ok(std::move(body));
    }
    return fail(404, "未知方法");
}

}  // namespace hub
