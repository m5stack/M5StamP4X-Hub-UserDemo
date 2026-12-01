#include "usb_storage.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

#include "board/board.hpp"
#include "core/config_store.hpp"
#include "core/port_engine.hpp"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "system/power.hpp"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"
#include "usb/usb_host.h"

namespace hub {
namespace {
constexpr const char* TAG        = "usb_msc";
constexpr const char* kMountPath = "/usb";
UsbStorage* gInstance            = nullptr;

enum class UsbMsgType { Quit, Connected, Disconnected };
struct UsbMsg {
    UsbMsgType type;
    uint8_t addr;
    void* handle;
};

void mscEventCallback(const msc_host_event_t* event, void*)
{
    if (gInstance == nullptr || event == nullptr) return;
    if (event->event == msc_host_event_t::MSC_DEVICE_CONNECTED) {
        gInstance->onMscConnected(event->device.address);
    } else if (event->event == msc_host_event_t::MSC_DEVICE_DISCONNECTED) {
        gInstance->onMscDisconnected(event->device.handle);
    }
}

bool validRelPath(const std::string& rel)
{
    if (rel.size() > 160) return false;
    if (rel.find('\\') != std::string::npos || rel.find("..") != std::string::npos) return false;
    return true;
}

std::string normalizeRelPath(const std::string& raw)
{
    std::string s = raw;
    while (!s.empty() && s.front() == '/') s.erase(s.begin());
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool fileExists(const char* path)
{
    struct stat st = {};
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

std::string wcsToAscii(const wchar_t* src, size_t maxLen)
{
    std::string out;
    if (src == nullptr) return out;
    for (size_t i = 0; i < maxLen && src[i] != 0; ++i) {
        const wchar_t ch = src[i];
        if (ch >= 32 && ch < 127) out.push_back(static_cast<char>(ch));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace

void UsbStorage::init(Board* board, ConfigStore* config, PortEngine* ports, PowerMonitor* power)
{
    board_    = board;
    config_   = config;
    ports_    = ports;
    power_    = power;
    gInstance = this;
}

void UsbStorage::onMscConnected(uint8_t usbAddr)
{
    if (eventQueue_ == nullptr) return;
    UsbMsg msg{UsbMsgType::Connected, usbAddr, nullptr};
    xQueueSend(static_cast<QueueHandle_t>(eventQueue_), &msg, 0);
}

void UsbStorage::onMscDisconnected(void* deviceHandle)
{
    if (eventQueue_ == nullptr) return;
    UsbMsg msg{UsbMsgType::Disconnected, 0, deviceHandle};
    xQueueSend(static_cast<QueueHandle_t>(eventQueue_), &msg, 0);
}

esp_err_t UsbStorage::setEnabled(bool enable, std::string* error)
{
    if (enable == enabled_.load()) return ESP_OK;

    if (enable) {
        // Ensure PORT.14 (G26/G27) is idle before claiming USB1 D-/D+.
        if (ports_ != nullptr) {
            Json patch      = Json::object();
            patch["id"]     = Json::number(14);
            patch["mode"]   = Json::string("off");
            patch["device"] = Json::string("");
            patch["power"]  = Json::boolean(false);
            ports_->setPort(patch, nullptr);
        }
        if (board_ != nullptr) board_->setUsbPower(true);
        vTaskDelay(pdMS_TO_TICKS(150));

        if (!hostStarted_) {
            eventQueue_ = xQueueCreate(8, sizeof(UsbMsg));
            if (eventQueue_ == nullptr) {
                if (error != nullptr) *error = "USB 队列创建失败";
                return ESP_ERR_NO_MEM;
            }
            hostStarted_ = true;
            xTaskCreate(hostTaskEntry, "usb_host", 4096, this, 5, nullptr);
            xTaskCreate(workerTaskEntry, "usb_worker", 6144, this, 4, nullptr);
        }
        enabled_.store(true);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            error_.clear();
        }
        ESP_LOGI(TAG, "USB-A MSC storage enabled");
        return ESP_OK;
    }

    // Disable cleanly: stop logging, unmount any drive, cut 5V VBUS.
    // Keep USB host tasks alive to avoid teardown race conditions on hot-toggle.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        logging_ = false;
    }
    enabled_.store(false);
    unmountDevice();
    if (board_ != nullptr) board_->setUsbPower(false);
    ESP_LOGI(TAG, "USB-A MSC storage disabled");
    return ESP_OK;
}

void UsbStorage::hostTaskEntry(void* arg)
{
    static_cast<UsbStorage*>(arg)->hostTask();
    vTaskDelete(nullptr);
}

void UsbStorage::hostTask()
{
    usb_host_config_t hostCfg = {};
    hostCfg.intr_flags        = ESP_INTR_FLAG_LEVEL1;
    if (usb_host_install(&hostCfg) != ESP_OK) {
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = "USB Host 安装失败";
        enabled_.store(false);
        return;
    }
    msc_host_driver_config_t mscCfg = {};
    mscCfg.create_backround_task    = true;
    mscCfg.task_priority            = 5;
    mscCfg.stack_size               = 4096;
    mscCfg.callback                 = mscEventCallback;
    if (msc_host_install(&mscCfg) != ESP_OK) {
        usb_host_uninstall();
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = "MSC 驱动安装失败";
        enabled_.store(false);
        return;
    }
    while (true) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(pdMS_TO_TICKS(100), &flags);
    }
}

void UsbStorage::workerTaskEntry(void* arg)
{
    static_cast<UsbStorage*>(arg)->workerTask();
    vTaskDelete(nullptr);
}

void UsbStorage::workerTask()
{
    while (true) {
        UsbMsg msg{};
        if (eventQueue_ != nullptr &&
            xQueueReceive(static_cast<QueueHandle_t>(eventQueue_), &msg, pdMS_TO_TICKS(500)) == pdTRUE) {
            if (msg.type == UsbMsgType::Connected && enabled_.load())
                mountDevice(msg.addr);
            else if (msg.type == UsbMsgType::Disconnected)
                unmountDevice();
        }
        if (enabled_.load() && mounted_.load()) {
            bool shouldLog = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                const int64_t now = esp_timer_get_time();
                if (logging_ && (now - lastLogUs_) >= static_cast<int64_t>(logIntervalSec_) * 1000000LL) {
                    shouldLog  = true;
                    lastLogUs_ = now;
                }
            }
            if (shouldLog) appendCsvRow();
        }
    }
}

void UsbStorage::mountDevice(uint8_t usbAddr)
{
    unmountDevice();
    msc_host_device_handle_t dev = nullptr;
    if (msc_host_install_device(usbAddr, &dev) != ESP_OK) {
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = "U 盘识别失败";
        return;
    }
    esp_vfs_fat_mount_config_t mountCfg = {};
    mountCfg.format_if_mount_failed     = false;
    mountCfg.max_files                  = 4;
    mountCfg.allocation_unit_size       = 16 * 1024;
    msc_host_vfs_handle_t vfs           = nullptr;
    if (msc_host_vfs_register(dev, kMountPath, &mountCfg, &vfs) != ESP_OK) {
        msc_host_uninstall_device(dev);
        std::lock_guard<std::mutex> lock(mutex_);
        error_ = "U 盘挂载失败（请确认为 FAT32/exFAT）";
        return;
    }
    msc_host_device_info_t info = {};
    msc_host_get_device_info(dev, &info);
    uint64_t totalMb = (static_cast<uint64_t>(info.sector_count) * info.sector_size) / (1024ULL * 1024ULL);
    uint64_t freeMb  = 0;
    FATFS* fs        = nullptr;
    DWORD freeClust  = 0;
    if (f_getfree("0:", &freeClust, &fs) == FR_OK && fs != nullptr) {
        freeMb = (static_cast<uint64_t>(freeClust) * fs->csize * 512ULL) / (1024ULL * 1024ULL);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        mscDevice_  = dev;
        vfsHandle_  = vfs;
        vendor_     = wcsToAscii(info.iManufacturer, MSC_STR_DESC_SIZE);
        product_    = wcsToAscii(info.iProduct, MSC_STR_DESC_SIZE);
        capacityMb_ = totalMb;
        freeMb_     = freeMb;
        error_.clear();
    }
    mounted_.store(true);
    ESP_LOGI(TAG, "USB drive mounted: %s %s (%llu MB)", vendor_.c_str(), product_.c_str(),
             static_cast<unsigned long long>(totalMb));
}

void UsbStorage::unmountDevice()
{
    msc_host_vfs_handle_t vfs    = nullptr;
    msc_host_device_handle_t dev = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        logging_   = false;
        vfs        = static_cast<msc_host_vfs_handle_t>(vfsHandle_);
        dev        = static_cast<msc_host_device_handle_t>(mscDevice_);
        vfsHandle_ = nullptr;
        mscDevice_ = nullptr;
        vendor_.clear();
        product_.clear();
        capacityMb_ = 0;
        freeMb_     = 0;
    }
    mounted_.store(false);
    if (vfs != nullptr) msc_host_vfs_unregister(vfs);
    if (dev != nullptr) msc_host_uninstall_device(dev);
}

void UsbStorage::appendCsvRow()
{
    std::string path;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!mounted_.load() || logFile_.empty()) return;
        path = std::string(kMountPath) + "/" + logFile_;
    }
    const Json pwr   = power_ != nullptr ? power_->status() : Json::object();
    const Json ports = ports_ != nullptr ? ports_->state() : Json::array();
    FILE* f          = std::fopen(path.c_str(), "a");
    if (f == nullptr) return;
    const long long sec = esp_timer_get_time() / 1000000LL;
    std::fprintf(f, "%lld,%.2f,%.2f,%.0f,\"", sec, pwr["bus_mv"].asInt(0) / 1000.0, pwr["current_ua"].asInt(0) / 1000.0,
                 pwr["power_uw"].asInt(0) / 1000.0);
    bool first = true;
    for (const Json& p : ports.items()) {
        if (p["mode"].asString("off") == "off") continue;
        if (!first) std::fputs("; ", f);
        first = false;
        std::fprintf(f, "P%d(%s):%s", p["id"].asInt(), p["mode"].asString().c_str(), p["metrics"].dump().c_str());
    }
    std::fputs("\"\n", f);
    std::fclose(f);
    std::lock_guard<std::mutex> lock(mutex_);
    logRows_++;
}

Json UsbStorage::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    Json json              = Json::object();
    json["enabled"]        = Json::boolean(enabled_.load());
    json["mounted"]        = Json::boolean(mounted_.load());
    json["vendor"]         = Json::string(vendor_);
    json["product"]        = Json::string(product_);
    json["capacity_mb"]    = Json::number(static_cast<double>(capacityMb_));
    json["free_mb"]        = Json::number(static_cast<double>(freeMb_));
    json["logging"]        = Json::boolean(logging_);
    json["log_file"]       = Json::string(logFile_);
    json["log_interval_s"] = Json::number(logIntervalSec_);
    json["log_rows"]       = Json::number(logRows_);
    json["error"]          = Json::string(error_);
    Json files             = Json::array();
    bool hasConfig         = false;
    bool hasOta            = false;
    if (mounted_.load()) {
        hasConfig = fileExists("/usb/hub-config.json");
        hasOta    = fileExists("/usb/stamp4x_hub.bin");
        DIR* dir  = opendir(kMountPath);
        if (dir != nullptr) {
            int count = 0;
            while (struct dirent* ent = readdir(dir)) {
                if (count >= 32) break;
                if (ent->d_name[0] == '.') continue;
                std::string full = std::string(kMountPath) + "/" + ent->d_name;
                struct stat st   = {};
                if (stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
                Json item    = Json::object();
                item["name"] = Json::string(ent->d_name);
                item["size"] = Json::number(static_cast<double>(st.st_size));
                files.push(std::move(item));
                count++;
            }
            closedir(dir);
        }
    }
    json["has_config"] = Json::boolean(hasConfig);
    json["has_ota"]    = Json::boolean(hasOta);
    json["files"]      = std::move(files);
    return json;
}

Json UsbStorage::listDir(const std::string& relPath) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    Json json       = Json::object();
    std::string rel = normalizeRelPath(relPath);
    json["mounted"] = Json::boolean(mounted_.load());
    json["path"]    = Json::string(rel);
    Json dirs       = Json::array();
    Json files      = Json::array();
    if (!mounted_.load() || !validRelPath(rel)) {
        json["entries"] = Json::array();
        return json;
    }
    const std::string base = rel.empty() ? std::string(kMountPath) : (std::string(kMountPath) + "/" + rel);
    DIR* dir               = opendir(base.c_str());
    if (dir != nullptr) {
        int count = 0;
        while (struct dirent* ent = readdir(dir)) {
            if (count >= 64) break;
            if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
            const std::string full = base + "/" + ent->d_name;
            struct stat st         = {};
            if (stat(full.c_str(), &st) != 0) continue;
            Json item    = Json::object();
            item["name"] = Json::string(ent->d_name);
            if (S_ISDIR(st.st_mode)) {
                item["type"] = Json::string("dir");
                item["size"] = Json::number(0);
                dirs.push(std::move(item));
            } else if (S_ISREG(st.st_mode)) {
                item["type"] = Json::string("file");
                item["size"] = Json::number(static_cast<double>(st.st_size));
                files.push(std::move(item));
            }
            count++;
        }
        closedir(dir);
    }
    Json entries = Json::array();
    for (const Json& d : dirs.items()) entries.push(d);
    for (const Json& f : files.items()) entries.push(f);
    json["entries"] = std::move(entries);
    return json;
}

esp_err_t UsbStorage::setLogging(bool enable, int intervalSec, std::string* error)
{
    if (!mounted_.load()) {
        if (error != nullptr) *error = "未挂载 U 盘";
        return ESP_ERR_INVALID_STATE;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    logIntervalSec_ = std::clamp(intervalSec > 0 ? intervalSec : logIntervalSec_, 1, 3600);
    if (!enable) {
        logging_ = false;
        return ESP_OK;
    }
    // Pick next available CSV filename.
    char name[32] = {};
    for (int i = 1; i <= 999; ++i) {
        std::snprintf(name, sizeof(name), "hub-log-%03d.csv", i);
        std::string full = std::string(kMountPath) + "/" + name;
        if (!fileExists(full.c_str())) break;
    }
    std::string full = std::string(kMountPath) + "/" + name;
    FILE* f          = std::fopen(full.c_str(), "w");
    if (f == nullptr) {
        if (error != nullptr) *error = "无法创建日志文件";
        return ESP_FAIL;
    }
    std::fputs("uptime_s,bus_v,current_ma,power_mw,ports\n", f);
    std::fclose(f);
    logFile_   = name;
    logRows_   = 0;
    lastLogUs_ = 0;
    logging_   = true;
    return ESP_OK;
}

esp_err_t UsbStorage::exportConfig(std::string* error)
{
    if (!mounted_.load() || config_ == nullptr) {
        if (error != nullptr) *error = "未挂载 U 盘";
        return ESP_ERR_INVALID_STATE;
    }
    const std::string text = config_->exportText();
    FILE* f                = std::fopen("/usb/hub-config.json", "w");
    if (f == nullptr) {
        if (error != nullptr) *error = "写入 hub-config.json 失败";
        return ESP_FAIL;
    }
    const size_t written = std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    if (written != text.size()) {
        if (error != nullptr) *error = "配置写入不完整";
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t UsbStorage::importConfig(std::string* error)
{
    if (!mounted_.load() || config_ == nullptr) {
        if (error != nullptr) *error = "未挂载 U 盘";
        return ESP_ERR_INVALID_STATE;
    }
    FILE* f = std::fopen("/usb/hub-config.json", "r");
    if (f == nullptr) {
        if (error != nullptr) *error = "U 盘根目录未找到 hub-config.json";
        return ESP_ERR_NOT_FOUND;
    }
    std::string text;
    char buf[512];
    while (size_t n = std::fread(buf, 1, sizeof(buf), f)) {
        text.append(buf, n);
        if (text.size() > 32768) break;
    }
    std::fclose(f);
    const esp_err_t err = config_->importText(text, error);
    if (err == ESP_OK && ports_ != nullptr) ports_->applyAll(error);
    return err;
}

esp_err_t UsbStorage::startOfflineOta(const std::string& filename, std::string* error)
{
    if (!mounted_.load()) {
        if (error != nullptr) *error = "未挂载 U 盘";
        return ESP_ERR_INVALID_STATE;
    }
    const std::string name = normalizeRelPath(filename.empty() ? "stamp4x_hub.bin" : filename);
    if (name.empty() || !validRelPath(name)) {
        if (error != nullptr) *error = "文件名不合法";
        return ESP_ERR_INVALID_ARG;
    }
    const std::string full = std::string(kMountPath) + "/" + name;
    struct stat st         = {};
    if (stat(full.c_str(), &st) != 0 || st.st_size <= 0) {
        if (error != nullptr) *error = "U 盘未找到固件文件 " + name;
        return ESP_ERR_NOT_FOUND;
    }
    const esp_partition_t* partition = esp_ota_get_next_update_partition(nullptr);
    esp_ota_handle_t handle          = 0;
    if (partition == nullptr || esp_ota_begin(partition, static_cast<size_t>(st.st_size), &handle) != ESP_OK) {
        if (error != nullptr) *error = "OTA 分区准备失败";
        return ESP_FAIL;
    }
    FILE* f = std::fopen(full.c_str(), "rb");
    if (f == nullptr) {
        esp_ota_abort(handle);
        if (error != nullptr) *error = "无法打开固件文件";
        return ESP_FAIL;
    }
    uint8_t buf[4096];
    bool ok = true;
    while (size_t n = std::fread(buf, 1, sizeof(buf), f)) {
        if (esp_ota_write(handle, buf, n) != ESP_OK) {
            ok = false;
            break;
        }
    }
    std::fclose(f);
    if (!ok) {
        esp_ota_abort(handle);
        if (error != nullptr) *error = "OTA 写入失败";
        return ESP_FAIL;
    }
    if (esp_ota_end(handle) != ESP_OK || esp_ota_set_boot_partition(partition) != ESP_OK) {
        if (error != nullptr) *error = "OTA 校验或切换分区失败";
        return ESP_FAIL;
    }
    xTaskCreate(
        [](void*) {
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        },
        "usb_ota_reboot", 2048, nullptr, 5, nullptr);
    return ESP_OK;
}

std::string UsbStorage::safeFilePath(const std::string& filename) const
{
    const std::string rel = normalizeRelPath(filename);
    if (!mounted_.load() || rel.empty() || !validRelPath(rel)) return {};
    return std::string(kMountPath) + "/" + rel;
}

}  // namespace hub
