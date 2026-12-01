#include "hub/config_model.hpp"

#include "hub/resource_plan.hpp"

namespace hub {

HubConfig defaultConfig()
{
    HubConfig config;
    config.ports.resize(kPortCount);
    for (int i = 0; i < kPortCount; ++i) {
        config.ports[i].id       = i;
        config.ports[i].settings = Json::object();
    }
    return config;
}

Json configToJson(const HubConfig& config, bool forStorage)
{
    Json json             = Json::object();
    json["schema"]        = Json::number(config.schema);
    json["name"]          = Json::string(config.name);
    json["password_set"]  = Json::boolean(!config.password.empty());
    json["api_token_set"] = Json::boolean(!config.apiToken.empty());
    json["open_port_api"] = Json::boolean(config.openPortApi);

    json["ap_enabled"]      = Json::boolean(config.apEnabled);
    json["ap_ssid"]         = Json::string(config.apSsid);
    json["ap_password_set"] = Json::boolean(!config.apPassword.empty());
    json["ap_channel"]      = Json::number(config.apChannel);

    json["sta_enabled"]      = Json::boolean(config.staEnabled);
    json["sta_ssid"]         = Json::string(config.staSsid);
    json["sta_password_set"] = Json::boolean(!config.staPassword.empty());

    if (forStorage) {
        json["password"]     = Json::string(config.password);
        json["api_token"]    = Json::string(config.apiToken);
        json["ap_password"]  = Json::string(config.apPassword);
        json["sta_password"] = Json::string(config.staPassword);
    }

    Json ports = Json::array();
    for (const PortConfig& port : config.ports) {
        Json item        = Json::object();
        item["id"]       = Json::number(port.id);
        item["power"]    = Json::boolean(port.power);
        item["mode"]     = Json::string(port.mode);
        item["device"]   = Json::string(port.device);
        item["settings"] = port.settings.isObject() ? port.settings : Json::object();
        ports.push(std::move(item));
    }
    json["ports"] = std::move(ports);
    return json;
}

bool configFromJson(const Json& json, HubConfig& config, std::string* error)
{
    if (!json.isObject()) {
        if (error != nullptr) *error = "配置必须是对象";
        return false;
    }
    if (json.find("schema") != nullptr && json["schema"].asInt(kConfigSchema) != kConfigSchema) {
        if (error != nullptr) *error = "配置版本不兼容";
        return false;
    }
    HubConfig next = config.ports.size() == static_cast<size_t>(kPortCount) ? config : defaultConfig();
    next.schema    = kConfigSchema;
    if (json.find("name") != nullptr) next.name = json["name"].asString(next.name);
    // Only an already hashed value is accepted here (NVS load and auth.change).
    // Plain text from clients or imported files is ignored, never stored.
    if (json.find("password") != nullptr) {
        const std::string value = json["password"].asString();
        if (value.rfind("sha256$", 0) == 0) next.password = value;
    }
    if (json.find("api_token") != nullptr) {
        const std::string tok = json["api_token"].asString();
        if (tok.empty() || (tok.size() >= 16 && tok.size() <= 96)) {
            next.apiToken = tok;
        }
    }
    if (json.find("open_port_api") != nullptr) {
        next.openPortApi = json["open_port_api"].asBool(next.openPortApi);
    }

    if (json.find("ap_enabled") != nullptr) {
        next.apEnabled = json["ap_enabled"].asBool(next.apEnabled);
    }
    if (json.find("ap_ssid") != nullptr) {
        const std::string ssid = json["ap_ssid"].asString();
        if (ssid.size() > 32) {
            if (error != nullptr) *error = "AP 名称最长 32 字节";
            return false;
        }
        next.apSsid = ssid;
    }
    if (json.find("ap_password") != nullptr) {
        const std::string pass = json["ap_password"].asString();
        if (!pass.empty() && (pass.size() < 8 || pass.size() > 63)) {
            if (error != nullptr) *error = "AP 密码需留空（免密）或填写 8–63 位";
            return false;
        }
        next.apPassword = pass;
    }
    if (json.find("ap_channel") != nullptr) next.apChannel = json["ap_channel"].asInt(next.apChannel);
    if (next.apChannel < 1 || next.apChannel > 13) next.apChannel = 6;

    if (json.find("sta_enabled") != nullptr) {
        next.staEnabled = json["sta_enabled"].asBool(next.staEnabled);
    }
    if (json.find("sta_ssid") != nullptr) {
        const std::string ssid = json["sta_ssid"].asString();
        if (ssid.size() > 32) {
            if (error != nullptr) *error = "Wi-Fi SSID 最长 32 字节";
            return false;
        }
        next.staSsid = ssid;
    }
    if (json.find("sta_password") != nullptr) {
        const std::string pass = json["sta_password"].asString();
        if (pass.size() > 63) {
            if (error != nullptr) *error = "Wi-Fi 密码最长 63 位";
            return false;
        }
        next.staPassword = pass;
    }
    if (next.staEnabled && next.staSsid.empty()) {
        if (error != nullptr) *error = "开启连接 Wi-Fi 时请填写或选择 SSID";
        return false;
    }

    if (const Json* ports = json.find("ports")) {
        if (!ports->isArray()) {
            if (error != nullptr) *error = "ports 必须是数组";
            return false;
        }
        for (const Json& item : ports->items()) {
            const int id = item["id"].asInt(-1);
            if (id < 0 || id >= kPortCount) {
                if (error != nullptr) *error = "端口号超出 0-15";
                return false;
            }
            PortConfig& port = next.ports[id];
            if (item.find("power") != nullptr) port.power = item["power"].asBool(port.power);
            if (item.find("mode") != nullptr) port.mode = item["mode"].asString(port.mode);
            if (item.find("device") != nullptr) port.device = item["device"].asString();
            if (item.find("settings") != nullptr && item["settings"].isObject()) port.settings = item["settings"];
        }
    }
    std::vector<PortRequest> requests;
    for (const PortConfig& port : next.ports) {
        if (port.mode == "off") continue;
        PortRequest request;
        request.id      = port.id;
        request.mode    = port.mode;
        request.fastI2c = port.settings["fast_i2c"].asBool(false);
        request.pwmFreq = port.mode == "servo" ? 50 : port.settings["freq"].asInt(1000);
        requests.push_back(request);
    }
    const std::vector<PortAssignment> plan = planResources(requests);
    for (const PortAssignment& item : plan) {
        if (!item.ok) {
            if (error != nullptr) *error = "PORT." + std::to_string(item.id) + " " + item.error;
            return false;
        }
    }
    config = std::move(next);
    return true;
}

bool configFromText(const std::string& text, HubConfig& config, std::string* error)
{
    std::string parseError;
    const Json json = Json::parse(text, &parseError);
    if (!parseError.empty()) {
        if (error != nullptr) *error = parseError;
        return false;
    }
    return configFromJson(json, config, error);
}

}  // namespace hub
