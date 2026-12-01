#include "web_server.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "web_assets.hpp"

namespace hub {
namespace {
constexpr const char* TAG = "web";
Services* gServices       = nullptr;
httpd_handle_t gServer    = nullptr;
std::mutex gClientsMutex;
std::vector<int> gClients;

std::string tokenOf(httpd_req_t* request)
{
    char header[128] = {};
    if (httpd_req_get_hdr_value_str(request, "Authorization", header, sizeof(header)) == ESP_OK && header[0] != '\0') {
        return header;
    }
    if (httpd_req_get_hdr_value_str(request, "X-API-Key", header, sizeof(header)) == ESP_OK && header[0] != '\0') {
        return header;
    }
    char query[160] = {};
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK) {
        char tok[96] = {};
        if (httpd_query_key_value(query, "token", tok, sizeof(tok)) == ESP_OK && tok[0] != '\0') {
            return tok;
        }
    }
    return {};
}

std::string readBody(httpd_req_t* request, size_t limit)
{
    std::string body;
    int remaining = request->content_len;
    if (remaining < 0 || static_cast<size_t>(remaining) > limit) return {};
    while (remaining > 0) {
        char buffer[256];
        const int count = httpd_req_recv(request, buffer, remaining > 256 ? 256 : remaining);
        if (count == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (count <= 0) break;
        body.append(buffer, static_cast<size_t>(count));
        remaining -= count;
    }
    return body;
}

void setCorsHeaders(httpd_req_t* request)
{
    httpd_resp_set_hdr(request, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(request, "Access-Control-Allow-Private-Network", "true");
    httpd_resp_set_hdr(request, "Access-Control-Allow-Methods", "GET, POST, PUT, OPTIONS");
    httpd_resp_set_hdr(request, "Access-Control-Allow-Headers", "Content-Type, Authorization, X-API-Key");
}

void sendJson(httpd_req_t* request, const ApiResult& result)
{
    setCorsHeaders(request);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const char* status = "200 OK";
    if (result.code == 401)
        status = "401 Unauthorized";
    else if (result.code == 404)
        status = "404 Not Found";
    else if (result.code != 200)
        status = "400 Bad Request";
    httpd_resp_set_status(request, status);
    const std::string text = result.body.dump();
    httpd_resp_send(request, text.c_str(), static_cast<ssize_t>(text.size()));
}

ApiResult dispatch(httpd_req_t* request)
{
    const std::string uri  = request->uri;
    const std::string path = uri.substr(0, uri.find('?'));
    const std::string body = readBody(request, 16384);
    std::string error;
    if (request->content_len > 16384) {
        ApiResult tooLarge;
        tooLarge.code          = 400;
        tooLarge.body["ok"]    = Json::boolean(false);
        tooLarge.body["code"]  = Json::number(400);
        tooLarge.body["error"] = Json::string("请求体超过 16 KB");
        return tooLarge;
    }
    Json params = body.empty() ? Json::object() : Json::parse(body, &error);
    if (!error.empty()) {
        ApiResult invalid;
        invalid.code          = 400;
        invalid.body["ok"]    = Json::boolean(false);
        invalid.body["code"]  = Json::number(400);
        invalid.body["error"] = Json::string("请求体不是有效的 JSON");
        return invalid;
    }
    std::string method;
    if (path == "/api/v1/info")
        method = "system.info";
    else if (path == "/api/v1/state" || path == "/api/v1/ports")
        method = "ports.get";
    else if (path == "/api/v1/network/scan")
        method = "network.scan";
    else if (path == "/api/v1/network" && request->method == HTTP_GET)
        method = "network.get";
    else if (path == "/api/v1/network")
        method = "network.set";
    else if (path == "/api/v1/devices/catalog")
        method = "devices.catalog";
    else if (path == "/api/v1/power")
        method = "power.get";
    else if (path == "/api/v1/auth/login")
        method = "auth.login";
    else if (path == "/api/v1/auth/change")
        method = "auth.change";
    else if (path == "/api/v1/auth/token" && request->method == HTTP_GET)
        method = "auth.token.get";
    else if (path == "/api/v1/auth/token")
        method = "auth.token.rotate";
    else if (path == "/api/v1/config/export")
        method = "config.export";
    else if (path == "/api/v1/config/import")
        method = "config.import";
    else if (path == "/api/v1/usb")
        method = "usb.status";
    else if (path == "/api/v1/usb/files")
        method = "usb.files";
    else if (path == "/api/v1/usb/enable")
        method = "usb.enable";
    else if (path == "/api/v1/usb/log")
        method = "usb.log";
    else if (path == "/api/v1/usb/config/export")
        method = "usb.config.export";
    else if (path == "/api/v1/usb/config/import")
        method = "usb.config.import";
    else if (path == "/api/v1/usb/ota")
        method = "usb.ota";
    else if (path == "/api/v1/system/led")
        method = "system.led";
    else if (path == "/api/v1/system/reboot")
        method = "system.reboot";
    else if (path == "/api/v1/system/factory-reset")
        method = "system.factory_reset";
    else if (path == "/api/v1/rpc")
        method = params["method"].asString();
    else if (path == "/api/v1/ports/power-off-all")
        method = "ports.power_off_all";
    else if (path.rfind("/api/v1/ports/", 0) == 0) {
        const int id = std::atoi(path.c_str() + std::strlen("/api/v1/ports/"));
        params["id"] = Json::number(id);
        if (path.find("/action") != std::string::npos) {
            method = "ports.action";
        } else if (request->method == HTTP_GET) {
            method = "ports.get_one";
        } else {
            method = "ports.set";
        }
    }
    if (method.empty()) {
        ApiResult missing;
        missing.code          = 404;
        missing.body["ok"]    = Json::boolean(false);
        missing.body["error"] = Json::string("未知接口");
        return missing;
    }
    if (method == "ports.action" || method == "config.import") {
        if (params.find("params") != nullptr && params["params"].isObject()) {
            Json inner = params["params"];
            if (params.find("id") != nullptr) inner["id"] = params["id"];
            params = std::move(inner);
        }
    }
    if (path == "/api/v1/rpc" && params.find("params") != nullptr) {
        Json inner             = params["params"];
        const std::string name = method;
        params                 = inner.isObject() ? inner : Json::object();
        return invokeApi(*gServices, name, params, tokenOf(request));
    }
    return invokeApi(*gServices, method, params, tokenOf(request));
}

esp_err_t usbDownloadHandler(httpd_req_t* request)
{
    setCorsHeaders(request);
    if (gServices->auth != nullptr) gServices->auth->setStored(gServices->config->get().password);
    char query[160] = {};
    httpd_req_get_url_query_str(request, query, sizeof(query));
    char tokenParam[96] = {};
    std::string tok     = tokenOf(request);
    if (tok.empty() && httpd_query_key_value(query, "token", tokenParam, sizeof(tokenParam)) == ESP_OK) {
        tok = tokenParam;
    }
    if (gServices->auth != nullptr && !gServices->auth->allows(tok)) {
        ApiResult denied;
        denied.code          = 401;
        denied.body["ok"]    = Json::boolean(false);
        denied.body["error"] = Json::string("需要登录");
        sendJson(request, denied);
        return ESP_OK;
    }
    char rawFile[160] = {};
    if (httpd_query_key_value(query, "file", rawFile, sizeof(rawFile)) != ESP_OK || gServices->usb == nullptr) {
        httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "missing file");
        return ESP_OK;
    }
    // Minimal URL percent-decoding for '/' (%2F) and spaces (%20).
    std::string filename;
    for (size_t i = 0; rawFile[i] != '\0'; ++i) {
        if (rawFile[i] == '%' && rawFile[i + 1] && rawFile[i + 2]) {
            char hex[3] = {rawFile[i + 1], rawFile[i + 2], '\0'};
            filename.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            i += 2;
        } else if (rawFile[i] == '+') {
            filename.push_back(' ');
        } else {
            filename.push_back(rawFile[i]);
        }
    }
    const std::string full = gServices->usb->safeFilePath(filename);
    if (full.empty()) {
        httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "not found");
        return ESP_OK;
    }
    FILE* f = std::fopen(full.c_str(), "rb");
    if (f == nullptr) {
        httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "not found");
        return ESP_OK;
    }
    const size_t slash         = filename.rfind('/');
    const std::string baseName = slash == std::string::npos ? filename : filename.substr(slash + 1);
    httpd_resp_set_type(request, "application/octet-stream");
    std::string disp = std::string("attachment; filename=\"") + baseName + "\"";
    httpd_resp_set_hdr(request, "Content-Disposition", disp.c_str());
    char buf[1024];
    while (size_t n = std::fread(buf, 1, sizeof(buf), f)) {
        if (httpd_resp_send_chunk(request, buf, static_cast<ssize_t>(n)) != ESP_OK) break;
    }
    std::fclose(f);
    httpd_resp_send_chunk(request, nullptr, 0);
    return ESP_OK;
}

esp_err_t otaHandler(httpd_req_t* request);
esp_err_t usbDownloadHandler(httpd_req_t* request);

esp_err_t apiHandler(httpd_req_t* request)
{
    if (request->method == HTTP_OPTIONS) {
        setCorsHeaders(request);
        httpd_resp_set_status(request, "204 No Content");
        httpd_resp_send(request, nullptr, 0);
        return ESP_OK;
    }
    constexpr const char* kUsbDlPath = "/api/v1/usb/download";
    const size_t usbDlLen            = std::strlen(kUsbDlPath);
    if (request->method == HTTP_GET && std::strncmp(request->uri, kUsbDlPath, usbDlLen) == 0 &&
        (request->uri[usbDlLen] == '\0' || request->uri[usbDlLen] == '?')) {
        return usbDownloadHandler(request);
    }
    // Match the path only; the URI carries "?confirm=yes".
    constexpr const char* kOtaPath = "/api/v1/system/ota";
    const size_t otaLen            = std::strlen(kOtaPath);
    if (request->method == HTTP_POST && std::strncmp(request->uri, kOtaPath, otaLen) == 0 &&
        (request->uri[otaLen] == '\0' || request->uri[otaLen] == '?')) {
        return otaHandler(request);
    }
    sendJson(request, dispatch(request));
    return ESP_OK;
}

esp_err_t otaHandler(httpd_req_t* request)
{
    char query[80] = {};
    httpd_req_get_url_query_str(request, query, sizeof(query));
    if (std::strstr(query, "confirm=yes") == nullptr) {
        ApiResult denied;
        denied.code          = 400;
        denied.body["ok"]    = Json::boolean(false);
        denied.body["error"] = Json::string("需要 confirm=yes");
        sendJson(request, denied);
        return ESP_OK;
    }
    if (gServices->auth != nullptr) gServices->auth->setStored(gServices->config->get().password);
    if (!gServices->auth->allows(tokenOf(request))) {
        ApiResult denied;
        denied.code          = 401;
        denied.body["ok"]    = Json::boolean(false);
        denied.body["error"] = Json::string("需要登录");
        sendJson(request, denied);
        return ESP_OK;
    }
    const esp_partition_t* partition = esp_ota_get_next_update_partition(nullptr);
    esp_ota_handle_t handle          = 0;
    if (partition == nullptr || request->content_len <= 0 ||
        esp_ota_begin(partition, static_cast<size_t>(request->content_len), &handle) != ESP_OK) {
        ApiResult failed;
        failed.code          = 400;
        failed.body["error"] = Json::string("OTA 启动失败");
        sendJson(request, failed);
        return ESP_OK;
    }
    int remaining = request->content_len;
    uint8_t buffer[1024];
    bool failed = false;
    while (remaining > 0) {
        const int count = httpd_req_recv(request, reinterpret_cast<char*>(buffer), remaining > 1024 ? 1024 : remaining);
        if (count == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (count <= 0 || esp_ota_write(handle, buffer, static_cast<size_t>(count)) != ESP_OK) {
            failed = true;
            break;
        }
        remaining -= count;
    }
    if (failed) {
        esp_ota_abort(handle);
        ApiResult result;
        result.code          = 400;
        result.body["ok"]    = Json::boolean(false);
        result.body["error"] = Json::string("OTA 写入失败");
        sendJson(request, result);
        return ESP_OK;
    }
    if (esp_ota_end(handle) != ESP_OK || esp_ota_set_boot_partition(partition) != ESP_OK) {
        ApiResult result;
        result.code          = 400;
        result.body["ok"]    = Json::boolean(false);
        result.body["error"] = Json::string("OTA 校验或切换分区失败");
        sendJson(request, result);
        return ESP_OK;
    }
    ApiResult result;
    result.body["ok"]         = Json::boolean(true);
    result.body["restarting"] = Json::boolean(true);
    sendJson(request, result);
    xTaskCreate(
        [](void*) {
            vTaskDelay(pdMS_TO_TICKS(400));
            esp_restart();
        },
        "ota_reboot", 2048, nullptr, 5, nullptr);
    return ESP_OK;
}

void registerClient(int fd)
{
    std::lock_guard<std::mutex> lock(gClientsMutex);
    if (std::find(gClients.begin(), gClients.end(), fd) == gClients.end()) gClients.push_back(fd);
    ESP_LOGI(TAG, "WebSocket client registered fd=%d clients=%u", fd, static_cast<unsigned>(gClients.size()));
}

void unregisterClient(int fd)
{
    std::lock_guard<std::mutex> lock(gClientsMutex);
    std::erase_if(gClients, [fd](int item) { return item == fd; });
}

void sendText(httpd_handle_t server, int fd, const std::string& text)
{
    httpd_ws_frame_t frame = {};
    frame.final            = true;
    frame.type             = HTTPD_WS_TYPE_TEXT;
    frame.payload          = reinterpret_cast<uint8_t*>(const_cast<char*>(text.c_str()));
    frame.len              = text.size();
    const esp_err_t err    = httpd_ws_send_frame_async(server, fd, &frame);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "WebSocket send fd=%d failed: %s", fd, esp_err_to_name(err));
        unregisterClient(fd);
    }
}

esp_err_t wsHandler(httpd_req_t* request)
{
    if (request->method == HTTP_GET) return ESP_OK;
    const int clientFd     = httpd_req_to_sockfd(request);
    httpd_ws_frame_t frame = {};
    if (httpd_ws_recv_frame(request, &frame, 0) != ESP_OK) {
        unregisterClient(clientFd);
        return ESP_FAIL;
    }
    if (frame.type == HTTPD_WS_TYPE_CLOSE) {
        unregisterClient(clientFd);
        return ESP_OK;
    }
    if (frame.len == 0) return ESP_OK;
    std::vector<uint8_t> payload(frame.len);
    frame.payload = payload.data();
    if (httpd_ws_recv_frame(request, &frame, frame.len) != ESP_OK) return ESP_FAIL;
    const std::string text(reinterpret_cast<char*>(payload.data()), payload.size());
    std::string error;
    const Json message = Json::parse(text, &error);
    if (!error.empty()) return ESP_OK;
    const std::string type = message["type"].asString();
    if (type == "subscribe") {
        const ApiResult state = invokeApi(*gServices, "ports.get", Json::object(), message["token"].asString());
        Json reply            = Json::object();
        if (state.code == 200) {
            // Only authorized subscribers receive broadcast pushes.
            registerClient(clientFd);
            reply["type"]  = Json::string("event");
            reply["topic"] = Json::string("ports");
            reply["data"]  = state.body["ports"];
        } else {
            reply          = state.body;
            reply["type"]  = Json::string("error");
            reply["topic"] = Json::string("subscribe");
        }
        httpd_ws_frame_t out     = {};
        const std::string dumped = reply.dump();
        out.final                = true;
        out.type                 = HTTPD_WS_TYPE_TEXT;
        out.payload              = reinterpret_cast<uint8_t*>(const_cast<char*>(dumped.c_str()));
        out.len                  = dumped.size();
        return httpd_ws_send_frame(request, &out);
    }
    if (type != "rpc") return ESP_OK;
    Json params              = message.find("params") != nullptr ? message["params"] : Json::object();
    const ApiResult result   = invokeApi(*gServices, message["method"].asString(), params, message["token"].asString());
    Json reply               = result.body;
    reply["type"]            = Json::string("rpc");
    reply["id"]              = message["id"].isNull() ? Json::number(0) : message["id"];
    httpd_ws_frame_t out     = {};
    const std::string dumped = reply.dump();
    out.final                = true;
    out.type                 = HTTPD_WS_TYPE_TEXT;
    out.payload              = reinterpret_cast<uint8_t*>(const_cast<char*>(dumped.c_str()));
    out.len                  = dumped.size();
    return httpd_ws_send_frame(request, &out);
}

bool captive(const std::string& path)
{
    return path == "/generate_204" || path == "/gen_204" || path == "/hotspot-detect.html" || path == "/ncsi.txt" ||
           path == "/connecttest.txt" || path == "/fwlink" || path == "/success.txt";
}

esp_err_t staticHandler(httpd_req_t* request)
{
    std::string path = request->uri;
    path             = path.substr(0, path.find('?'));
    if (captive(path)) {
        httpd_resp_set_status(request, "302 Found");
        httpd_resp_set_hdr(request, "Location", "http://192.168.4.1/");
        httpd_resp_send(request, nullptr, 0);
        return ESP_OK;
    }
    if (path == "/") path = "/index.html";
    const WebAsset* asset = findWebAsset(path.c_str());
    if (asset == nullptr) asset = findWebAsset("/index.html");
    if (asset == nullptr) {
        httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "not found");
        return ESP_OK;
    }
    httpd_resp_set_type(request, asset->type);
    if (asset->gzip) httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
    // Vite assets carry a content hash and images change only with a firmware update.
    const bool hashed = path.rfind("/assets/", 0) == 0;
    const bool media  = path.rfind("/devices/", 0) == 0 || path.rfind("/board/", 0) == 0;
    httpd_resp_set_hdr(request, "Cache-Control",
                       hashed ? "public, max-age=31536000, immutable" : (media ? "public, max-age=86400" : "no-cache"));
    httpd_resp_send(request, reinterpret_cast<const char*>(asset->data), static_cast<ssize_t>(asset->size));
    return ESP_OK;
}

void broadcast(const std::string& text)
{
    if (gServer == nullptr) return;
    std::vector<int> clients;
    {
        std::lock_guard<std::mutex> lock(gClientsMutex);
        clients = gClients;
    }
    ESP_LOGD(TAG, "WebSocket broadcast clients=%u bytes=%u", static_cast<unsigned>(clients.size()),
             static_cast<unsigned>(text.size()));
    for (int fd : clients) sendText(gServer, fd, text);
}

}  // namespace

esp_err_t WebServer::start(Services* services, EventBus* events)
{
    gServices               = services;
    httpd_config_t config   = HTTPD_DEFAULT_CONFIG();
    config.server_port      = 80;
    config.max_uri_handlers = 16;
    config.max_open_sockets = 20;  // browsers open ~6 per host plus the WebSocket; reloads leave old ones open
    config.lru_purge_enable = true;
    config.stack_size       = 24576;
    config.uri_match_fn     = httpd_uri_match_wildcard;
    if (httpd_start(&gServer, &config) != ESP_OK) return ESP_FAIL;

    const httpd_method_t methods[] = {HTTP_GET, HTTP_PUT, HTTP_POST, HTTP_OPTIONS};
    for (httpd_method_t method : methods) {
        httpd_uri_t uri = {};
        uri.uri         = "/api/*";
        uri.method      = method;
        uri.handler     = apiHandler;
        httpd_register_uri_handler(gServer, &uri);
    }
    httpd_uri_t ws  = {};
    ws.uri          = "/ws";
    ws.method       = HTTP_GET;
    ws.handler      = wsHandler;
    ws.is_websocket = true;
    httpd_register_uri_handler(gServer, &ws);
    httpd_uri_t files = {};
    files.uri         = "/*";
    files.method      = HTTP_GET;
    files.handler     = staticHandler;
    httpd_register_uri_handler(gServer, &files);
    events->subscribe([](const std::string& topic, const std::string& json) {
        broadcast(std::string("{\"type\":\"event\",\"topic\":\"") + topic + "\",\"data\":" + json + "}");
    });
    ESP_LOGI(TAG, "HTTP server :80");
    return ESP_OK;
}

}  // namespace hub
