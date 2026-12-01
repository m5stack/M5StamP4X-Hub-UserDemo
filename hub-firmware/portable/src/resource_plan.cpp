#include "hub/resource_plan.hpp"

#include <set>

namespace hub {
namespace {

bool knownMode(const std::string& mode)
{
    return mode == "off" || mode == "gpio_in" || mode == "gpio_out" || mode == "pwm" || mode == "servo" ||
           mode == "adc" || mode == "i2c" || mode == "uart" || mode == "rgb" || mode == "chain";
}

void addPinWarnings(PortAssignment& out)
{
    if (out.mode == "off") return;
    if (out.id == 12) {
        out.warnings.push_back("PORT.12 的 G37 是 UART0 TX，上电时 ROM 会先输出启动日志");
    }
    if (out.id == 14 && out.mode != "i2c") {
        out.warnings.push_back("PORT.14 的 G26/G27 与 USB1 D-/D+ 共用");
    }
    if (out.id == 15) {
        out.warnings.push_back("PORT.15 的 G3/G2 与 FPC 屏复位和触摸中断共用");
    }
    if (out.id == 13 && out.mode == "i2c") {
        out.warnings.push_back("PORT.13 与系统 I2C 共用，地址 0x40/0x4F/0x6E 被 INA226、M5IOE1、M5PM1 占用");
    }
}

}  // namespace

std::vector<PortAssignment> planResources(const std::vector<PortRequest>& requests)
{
    std::vector<PortAssignment> result(kPortCount);
    std::set<int> seen;
    for (int i = 0; i < kPortCount; ++i) {
        result[i].id   = i;
        result[i].mode = "off";
        result[i].ok   = true;
    }

    int nextUart                       = 0;
    int nextLedc                       = 0;
    int ledcTimerFreq[kLedcTimerCount] = {};
    bool hwI2c1                        = false;
    int rgbCount                       = 0;

    for (const PortRequest& request : requests) {
        if (request.id < 0 || request.id >= kPortCount) continue;
        PortAssignment& out = result[request.id];
        if (!seen.insert(request.id).second) {
            out.ok    = false;
            out.error = "端口重复配置";
            continue;
        }
        out.mode = request.mode.empty() ? "off" : request.mode;
        if (!knownMode(out.mode)) {
            out.ok    = false;
            out.error = "未知端口模式";
            continue;
        }
        if (out.id == 13 && out.mode != "off" && out.mode != "i2c") {
            out.ok    = false;
            out.error = "PORT.13 只能关闭或作为 I2C";
            continue;
        }
        if (out.mode == "adc" && out.id > 9) {
            out.ok    = false;
            out.error = "只有 PORT.0 到 PORT.9 的 A 脚接 ADC";
            continue;
        }
        if (out.mode == "pwm" || out.mode == "servo") {
            if (nextLedc >= kLedcCount) {
                out.ok    = false;
                out.error = "LEDC 通道已用完（最多 8 路 PWM/舵机）";
                continue;
            }
            const int freq = out.mode == "servo" ? 50 : (request.pwmFreq > 0 ? request.pwmFreq : 1000);
            int timer      = -1;
            for (int t = 0; t < kLedcTimerCount; ++t) {
                if (ledcTimerFreq[t] == freq) {
                    timer = t;
                    break;
                }
            }
            if (timer < 0) {
                for (int t = 0; t < kLedcTimerCount; ++t) {
                    if (ledcTimerFreq[t] == 0) {
                        ledcTimerFreq[t] = freq;
                        timer            = t;
                        break;
                    }
                }
            }
            if (timer < 0) {
                out.ok    = false;
                out.error = "LEDC 定时器已用完（最多支持 4 种不同 PWM 频率）";
                continue;
            }
            out.ledc      = nextLedc++;
            out.ledcTimer = timer;
        }
        if (out.mode == "uart" || out.mode == "chain") {
            if (nextUart >= kUartCount) {
                out.ok    = false;
                out.error = "UART 已用完（最多 5 路 UART/Chain）";
                continue;
            }
            out.uart = nextUart++;
        }
        if (out.mode == "i2c") {
            if (out.id == 13) {
                out.hwI2c = 0;
            } else if (request.fastI2c) {
                if (hwI2c1) {
                    out.ok    = false;
                    out.error = "硬件 I2C1 只能分给一个端口";
                    continue;
                }
                hwI2c1    = true;
                out.hwI2c = 1;
            } else {
                out.softI2c = true;
            }
        }
        if (out.mode == "adc") out.usesAdc = true;
        if (out.mode == "rgb") {
            out.usesRmt = true;
            rgbCount++;
            if (rgbCount > kRmtPool) {
                out.warnings.push_back("RGB 超过 4 路时共用 RMT 通道池，刷新会变慢");
            }
        }
        addPinWarnings(out);
    }
    return result;
}

}  // namespace hub
