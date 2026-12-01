#pragma once

#include <string>
#include <vector>

namespace hub {

constexpr int kPortCount      = 16;
constexpr int kUartCount      = 5;
constexpr int kLedcCount      = 8;
constexpr int kLedcTimerCount = 4;
constexpr int kRmtPool        = 4;

struct PortRequest {
    int id = 0;
    std::string mode;
    bool fastI2c = false;
    int pwmFreq  = 0;
};

struct PortAssignment {
    int id = 0;
    std::string mode;
    bool ok = false;
    std::string error;
    std::vector<std::string> warnings;
    int uart      = -1;
    int hwI2c     = -1;
    bool softI2c  = false;
    int ledc      = -1;
    int ledcTimer = -1;
    bool usesRmt  = false;
    bool usesAdc  = false;
};

std::vector<PortAssignment> planResources(const std::vector<PortRequest>& requests);

}  // namespace hub
