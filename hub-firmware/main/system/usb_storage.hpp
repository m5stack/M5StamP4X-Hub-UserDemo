#pragma once

#include <atomic>
#include <mutex>
#include <string>

#include "esp_err.h"
#include "hub/json.hpp"

namespace hub {

class Board;
class ConfigStore;
class PortEngine;
class PowerMonitor;

class UsbStorage {
public:
    void init(Board* board, ConfigStore* config, PortEngine* ports, PowerMonitor* power);
    esp_err_t setEnabled(bool enabled, std::string* error = nullptr);
    bool enabled() const
    {
        return enabled_.load();
    }
    bool mounted() const
    {
        return mounted_.load();
    }

    Json status() const;
    Json listDir(const std::string& relPath) const;
    esp_err_t setLogging(bool enabled, int intervalSec, std::string* error = nullptr);
    esp_err_t exportConfig(std::string* error = nullptr);
    esp_err_t importConfig(std::string* error = nullptr);
    esp_err_t startOfflineOta(const std::string& filename, std::string* error = nullptr);
    std::string safeFilePath(const std::string& filename) const;

    // Internal callbacks invoked from C MSC/USB tasks.
    void onMscConnected(uint8_t usbAddr);
    void onMscDisconnected(void* deviceHandle);

private:
    static void hostTaskEntry(void* arg);
    static void workerTaskEntry(void* arg);
    void hostTask();
    void workerTask();
    void mountDevice(uint8_t usbAddr);
    void unmountDevice();
    void appendCsvRow();

    Board* board_        = nullptr;
    ConfigStore* config_ = nullptr;
    PortEngine* ports_   = nullptr;
    PowerMonitor* power_ = nullptr;

    mutable std::mutex mutex_;
    std::atomic<bool> enabled_{false};
    std::atomic<bool> mounted_{false};
    bool hostStarted_{false};

    void* mscDevice_  = nullptr;
    void* vfsHandle_  = nullptr;
    void* eventQueue_ = nullptr;

    std::string vendor_;
    std::string product_;
    uint64_t capacityMb_ = 0;
    uint64_t freeMb_     = 0;
    std::string error_;

    bool logging_       = false;
    int logIntervalSec_ = 5;
    int logRows_        = 0;
    std::string logFile_;
    int64_t lastLogUs_ = 0;
};

}  // namespace hub
