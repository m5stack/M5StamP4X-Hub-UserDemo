#pragma once

#include <mutex>

#include "driver/i2c_master.h"
#include "hub/json.hpp"

namespace hub {

class PowerMonitor {
public:
    void start(i2c_master_bus_handle_t bus);
    bool ready() const
    {
        return ready_;
    }
    Json status();

private:
    mutable std::mutex mutex_;
    bool ready_   = false;
    void* device_ = nullptr;
};

}  // namespace hub
