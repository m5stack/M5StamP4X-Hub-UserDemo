#include "drivers.hpp"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hub/chain_codec.hpp"
#include "util.hpp"

namespace hub {
namespace {

constexpr uint8_t kChainCmdEvent         = 0xE0;
constexpr uint8_t kChainCmdGetType       = 0xFB;
constexpr uint8_t kChainCmdGetVersion    = 0xFA;
constexpr uint8_t kChainCmdGetBrightness = 0x23;
constexpr uint8_t kChainCmdSetBrightness = 0x22;
constexpr uint8_t kChainCmdGetRgb        = 0x21;
constexpr uint8_t kChainCmdSetRgb        = 0x20;
constexpr uint8_t kChainCmdEnum          = 0xFE;
constexpr uint8_t kChainEnumIndex        = 0xFF;

constexpr uint16_t kChainTypeMono          = 0x000D;
constexpr uint16_t kChainTypeRgb           = 0x000E;
constexpr size_t kChainScrollTextMaxLength = 32;

constexpr uint8_t kDisplaySetMode        = 0x10;
constexpr uint8_t kDisplayGetMode        = 0x11;
constexpr uint8_t kDisplaySetPixel       = 0x30;
constexpr uint8_t kDisplaySetBuffer      = 0x31;
constexpr uint8_t kDisplayGetBuffer      = 0x33;
constexpr uint8_t kDisplaySetChar        = 0x34;
constexpr uint8_t kDisplaySetScroll      = 0x40;
constexpr uint8_t kDisplayGetScroll      = 0x41;
constexpr uint8_t kDisplaySetScrollState = 0x42;
constexpr uint8_t kDisplayGetScrollState = 0x43;
constexpr uint8_t kDisplaySetRotation    = 0xE0;
constexpr uint8_t kDisplayGetRotation    = 0xE1;
constexpr uint8_t kDisplaySetBrightness  = 0xE2;
constexpr uint8_t kDisplayGetBrightness  = 0xE3;
constexpr uint8_t kDisplayClear          = 0xE4;

constexpr size_t kMaxEventsPerDevice = 12;
constexpr int kMaxDevices            = 16;
constexpr int64_t kStaticRefreshMs   = 10000;
constexpr int kRequestTimeoutMs      = 50;

struct ChainEvent {
    int64_t tsMs = 0;
    uint16_t raw = 0;
};

struct DeviceMemory {
    uint16_t type      = 0;
    int firmware       = 0;
    int direction      = -1;
    int threshold      = -1;
    uint8_t r          = 0;
    uint8_t g          = 170;
    uint8_t b          = 255;
    int brightness     = 50;
    bool staticValid   = false;
    int64_t staticAtMs = 0;
    bool online        = false;
    std::deque<ChainEvent> events;
};

bool isDisplayType(uint16_t type)
{
    return type == kChainTypeMono || type == kChainTypeRgb;
}

const char* displayName(uint16_t type)
{
    return type == kChainTypeRgb ? "Chain RGB" : "Chain Mono";
}

bool validScrollText(const std::string& text)
{
    if (text.empty() || text.size() > kChainScrollTextMaxLength) return false;
    for (const unsigned char ch : text) {
        if (ch < 32 || ch > 126) return false;
    }
    return true;
}

// Decoded when serialized so events that arrive before the device type is known still get a label.
std::string chainEventKey(uint16_t type, uint16_t raw)
{
    const uint8_t value  = static_cast<uint8_t>(raw & 0xFF);
    const uint8_t family = static_cast<uint8_t>(raw >> 8);

    std::string key = "unknown";
    if (type == 0x0001 || type == 0x0003 || type == 0x0004) {
        if (family == 0x00 && value <= 2) key = value == 0 ? "single" : (value == 1 ? "double" : "long");
    } else if (type == 0x0008) {
        if (family == 0x00 && value == 0)
            key = "single";
        else if (family == 0x04)
            key = value ? "pedal_on" : "pedal_off";
    } else if (type == 0x0007) {
        if (family == 0x04) key = value ? "open" : "closed";
    } else if (type == 0x000A) {
        if (family == 0x03) key = value ? "sound_high" : "sound_low";
    } else if (type == 0x0009) {
        if (family == 0x05) key = value ? "motion" : "motion_clear";
    } else if (type == 0x000F) {
        if (family == 0x0F) key = "env";
    } else if (type == 0x0010) {
        if (family == 0x10) key = "imu";
    } else if (type == 0x0011) {
        if (value <= 3) key = value == 0 ? "lux_low" : (value == 1 ? "lux_high" : "restored");
    }
    return key;
}

int64_t nowMs()
{
    return esp_timer_get_time() / 1000;
}

uint16_t readU16LE(const std::vector<uint8_t>& data, size_t offset)
{
    if (offset + 1 >= data.size()) return 0;
    return static_cast<uint16_t>(data[offset]) | (static_cast<uint16_t>(data[offset + 1]) << 8);
}

int16_t readI16LE(const std::vector<uint8_t>& data, size_t offset)
{
    return static_cast<int16_t>(readU16LE(data, offset));
}

int32_t readI32LE(const std::vector<uint8_t>& data, size_t offset)
{
    if (offset + 3 >= data.size()) return 0;
    return static_cast<int32_t>(static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1]) << 8) |
                                (static_cast<uint32_t>(data[offset + 2]) << 16) |
                                (static_cast<uint32_t>(data[offset + 3]) << 24));
}

uint32_t readU32LE(const std::vector<uint8_t>& data, size_t offset)
{
    return static_cast<uint32_t>(readI32LE(data, offset));
}

enum class ParamFormat : uint8_t {
    U8,
    U16,
    PairU8,
    PairU16,
    PairI32,
    PairU32,
    ButtonTime,
    WorkMode,
    OutputLevel,
    EnvTemp,
    SixAxis,
    ServoMode,
    ServoDuty,
    ServoFreq,
    Rgb24,
};

constexpr uint8_t kParamSaveFlash = 0x01;
constexpr uint8_t kParamHighFirst = 0x02;

struct ParamDescriptor {
    uint16_t type;
    const char* key;
    const char* label;
    const char* unit;
    const char* options;
    int32_t min;
    int32_t max;
    ParamFormat format;
    uint8_t getCmd;
    uint8_t setCmd;
    uint8_t arg;
    uint8_t flags;
};

#define PARAM_U8(T, K, L, U, O, LO, HI, G, S, FL)           \
    {                                                       \
        T, K, L, U, O, LO, HI, ParamFormat::U8, G, S, 0, FL \
    }
#define PARAM_U16(T, K, L, U, O, LO, HI, G, S, FL)           \
    {                                                        \
        T, K, L, U, O, LO, HI, ParamFormat::U16, G, S, 0, FL \
    }
#define PARAM_PAIR8(T, K, L, U, O, LO, HI, G, S, F, FL)         \
    {                                                           \
        T, K, L, U, O, LO, HI, ParamFormat::PairU8, G, S, F, FL \
    }
#define PARAM_PAIR16(T, K, L, U, O, LO, HI, G, S, F, FL)         \
    {                                                            \
        T, K, L, U, O, LO, HI, ParamFormat::PairU16, G, S, F, FL \
    }
#define PARAM_PAIR32(T, K, L, U, O, LO, HI, G, S, F, FL)         \
    {                                                            \
        T, K, L, U, O, LO, HI, ParamFormat::PairI32, G, S, F, FL \
    }
#define SERVO_MODE(N)                                                                                                  \
    {                                                                                                                  \
        12, "mode" #N, "CH" #N " 模式", "", "输入|输出|ADC|舵机|RGB|PWM", 0, 5, ParamFormat::ServoMode, 0x12, 0x10, N, \
            0                                                                                                          \
    }
#define SERVO_DUTY(N)                                                                                  \
    {                                                                                                  \
        12, "pwm" #N, "CH" #N " PWM 占空比", "%", "", 0, 100, ParamFormat::ServoDuty, 0x82, 0x80, N, 0 \
    }

// Descriptor order and ranges mirror M5Chain-To-EzData-UserDemo/include/chain_capabilities.h.
static const ParamDescriptor kChainParams[] = {
    {0, "led", "指示灯颜色", "", "color", 0, 0xFFFFFF, ParamFormat::Rgb24, 0x21, 0x20, 0, 0},
    PARAM_U8(0, "ledBri", "指示灯亮度", "%", "", 0, 100, 0x23, 0x22, kParamSaveFlash),
    PARAM_U8(1, "direct", "方向", "", "AB|BA", 0, 1, 0x16, 0x15, kParamSaveFlash),
    PARAM_U8(1, "report", "按键事件上报", "", "关|开", 0, 1, 0xE5, 0xE4, 0),
    {1, "double", "双击间隔", "ms", "100 ms|200 ms|300 ms|400 ms|500 ms|600 ms|700 ms|800 ms|900 ms|1000 ms", 0, 9,
     ParamFormat::ButtonTime, 0xE3, 0xE2, 0, 0},
    {1, "long", "长按时间", "s", "3 s|4 s|5 s|6 s|7 s|8 s|9 s|10 s", 0, 7, ParamFormat::ButtonTime, 0xE3, 0xE2, 1, 0},
    PARAM_U8(2, "direct", "方向", "", "顺时针|逆时针", 0, 1, 0x33, 0x32, kParamSaveFlash),
    PARAM_U8(3, "report", "按键事件上报", "", "关|开", 0, 1, 0xE5, 0xE4, 0),
    {3, "double", "双击间隔", "ms", "100 ms|200 ms|300 ms|400 ms|500 ms|600 ms|700 ms|800 ms|900 ms|1000 ms", 0, 9,
     ParamFormat::ButtonTime, 0xE3, 0xE2, 0, 0},
    {3, "long", "长按时间", "s", "3 s|4 s|5 s|6 s|7 s|8 s|9 s|10 s", 0, 7, ParamFormat::ButtonTime, 0xE3, 0xE2, 1, 0},
    PARAM_U8(4, "report", "按键事件上报", "", "关|开", 0, 1, 0xE5, 0xE4, 0),
    {4, "double", "双击间隔", "ms", "100 ms|200 ms|300 ms|400 ms|500 ms|600 ms|700 ms|800 ms|900 ms|1000 ms", 0, 9,
     ParamFormat::ButtonTime, 0xE3, 0xE2, 0, 0},
    {4, "long", "长按时间", "s", "3 s|4 s|5 s|6 s|7 s|8 s|9 s|10 s", 0, 7, ParamFormat::ButtonTime, 0xE3, 0xE2, 1, 0},
    PARAM_U8(5, "time", "积分时间", "ms", "", 20, 200, 0x52, 0x51, 0),
    PARAM_U8(5, "mode", "测量模式", "", "停止|单次|连续", 0, 2, 0x54, 0x53, 0),
    {6, "g1mode", "GPIO 1 模式", "", "|输出|输入|中断|ADC", 1, 4, ParamFormat::WorkMode, 0x70, 0x30, 1, 0},
    {6, "g2mode", "GPIO 2 模式", "", "|输出|输入|中断|ADC", 1, 4, ParamFormat::WorkMode, 0x70, 0x30, 2, 0},
    {6, "g1out", "GPIO 1 输出", "", "低|高", 0, 1, ParamFormat::OutputLevel, 0x41, 0x31, 1, 0},
    {6, "g2out", "GPIO 2 输出", "", "低|高", 0, 1, ParamFormat::OutputLevel, 0x41, 0x31, 2, 0},
    PARAM_U8(7, "direct", "方向", "", "递减|递增", 0, 1, 0x33, 0x32, kParamSaveFlash),
    PARAM_U8(7, "report", "开关事件上报", "", "关|开", 0, 1, 0xE2, 0xE1, 0),
    PARAM_PAIR16(7, "open", "开启阈值", "ADC", "", 1, 4095, 0x35, 0x34, 1, kParamSaveFlash | kParamHighFirst),
    PARAM_PAIR16(7, "close", "关闭阈值", "ADC", "", 0, 4094, 0x35, 0x34, 0, kParamSaveFlash | kParamHighFirst),
    PARAM_U8(8, "mode", "踏板模式", "", "点按|开关", 0, 1, 0xE4, 0xE3, kParamSaveFlash),
    PARAM_U8(8, "report", "按键事件上报", "", "关|开", 0, 1, 0xE6, 0xE5, 0),
    PARAM_U8(8, "cfgTime", "配置保持时间", "s", "", 0, 30, 0xE8, 0xE7, kParamSaveFlash),
    PARAM_U8(8, "overlay", "指示灯叠加", "", "bits:LED 0|LED 1|LED 2|LED 3", 0, 15, 0xEA, 0xE9, kParamSaveFlash),
    PARAM_U8(9, "report", "人体感应事件上报", "", "关|开", 0, 1, 0xE2, 0xE1, 0),
    PARAM_U8(9, "hold", "保持时间", "s", "", 0, 255, 0xE4, 0xE3, kParamSaveFlash),
    PARAM_U16(10, "thresh", "声音阈值", "ADC", "", 0, 4095, 0x33, 0x32, kParamSaveFlash),
    PARAM_U8(10, "report", "声音事件上报", "", "关|开", 0, 1, 0xE2, 0xE1, 0),
    PARAM_U16(10, "deboun", "触发间隔", "ms", "", 300, 1000, 0xE4, 0xE3, 0),
    PARAM_U8(11, "mode", "蜂鸣器模式", "", "定时|手动|音符", 0, 2, 0x31, 0x30, 0),
    PARAM_U16(11, "freq", "频率", "Hz", "", 100, 10000, 0x34, 0x33, 0),
    PARAM_U8(11, "duty", "占空比", "%", "", 0, 100, 0x36, 0x35, 0),
    PARAM_U8(11, "power", "蜂鸣器输出", "", "关|开", 0, 1, 0x38, 0x37, 0),
    SERVO_MODE(0),
    SERVO_DUTY(0),
    SERVO_MODE(1),
    SERVO_DUTY(1),
    SERVO_MODE(2),
    SERVO_DUTY(2),
    SERVO_MODE(3),
    SERVO_DUTY(3),
    SERVO_MODE(4),
    SERVO_DUTY(4),
    SERVO_MODE(5),
    SERVO_DUTY(5),
    SERVO_MODE(6),
    SERVO_DUTY(6),
    SERVO_MODE(7),
    SERVO_DUTY(7),
    {12, "freq0", "CH0–3 PWM 频率", "Hz", "", 1, 65535, ParamFormat::ServoFreq, 0x92, 0x90, 0, 0},
    {12, "freq1", "CH4–7 PWM 频率", "Hz", "", 1, 65535, ParamFormat::ServoFreq, 0x92, 0x90, 1, 0},
    PARAM_U8(13, "mode", "显示模式", "", "像素|滚动文字", 0, 1, 0x11, 0x10, 0),
    PARAM_U8(13, "bright", "显示亮度", "level", "", 0, 7, 0xE3, 0xE2, kParamSaveFlash),
    PARAM_U8(13, "rotate", "旋转", "", "0 度|90 度|180 度|270 度", 0, 3, 0xE1, 0xE0, kParamSaveFlash),
    PARAM_U8(14, "mode", "显示模式", "", "像素|滚动文字", 0, 1, 0x11, 0x10, 0),
    PARAM_U8(14, "bright", "显示亮度", "%", "", 0, 100, 0xE3, 0xE2, kParamSaveFlash),
    PARAM_U8(14, "rotate", "旋转", "", "0 度|90 度|180 度|270 度", 0, 3, 0xE1, 0xE0, kParamSaveFlash),
    PARAM_U8(15, "report", "事件源", "", "bits:温度|湿度|气压|海拔", 0, 15, 0xE2, 0xE1, 0),
    PARAM_U16(15, "sea", "海平面气压", "hPa", "", 1, 65535, 0x37, 0x36, 0),
    {15, "tempSrc", "温度来源", "", "AHT20|SPA06", 0, 1, ParamFormat::EnvTemp, 0xE4, 0xE3, 0, 0},
    {15, "tempLo", "温度下限", "C", "", 0, 254, ParamFormat::EnvTemp, 0xE4, 0xE3, 1, 0},
    {15, "tempHi", "温度上限", "C", "", 1, 255, ParamFormat::EnvTemp, 0xE4, 0xE3, 2, 0},
    PARAM_U8(15, "tempRt", "温度采样率", "", "1 Hz|2 Hz|4 Hz|8 Hz|16 Hz|32 Hz|64 Hz|128 Hz", 0, 7, 0x33, 0x32, 0),
    PARAM_U8(15, "presRt", "气压采样率", "", "1 Hz|2 Hz|4 Hz|8 Hz|16 Hz|32 Hz|64 Hz|128 Hz", 0, 7, 0x35, 0x34, 0),
    PARAM_PAIR8(15, "humLo", "湿度下限", "%", "", 0, 99, 0xE6, 0xE5, 0, 0),
    PARAM_PAIR8(15, "humHi", "湿度上限", "%", "", 1, 100, 0xE6, 0xE5, 1, 0),
    PARAM_PAIR16(15, "presLo", "气压下限", "hPa", "", 0, 65534, 0xE8, 0xE7, 0, 0),
    PARAM_PAIR16(15, "presHi", "气压上限", "hPa", "", 1, 65535, 0xE8, 0xE7, 1, 0),
    PARAM_PAIR32(15, "altLo", "海拔下限", "m", "", -10000, 100000, 0xEA, 0xE9, 0, 0),
    PARAM_PAIR32(15, "altHi", "海拔上限", "m", "", -10000, 100000, 0xEA, 0xE9, 1, 0),
    PARAM_U8(16, "accRng", "加速度量程", "", "2 g|16 g|4 g|8 g", 0, 3, 0x36, 0x35, 0),
    PARAM_U8(16, "gyroRng", "角速度量程", "", "250 dps|125 dps|500 dps||1000 dps||2000 dps", 0, 6, 0x38, 0x37, 0),
    PARAM_U8(16, "accOdr", "加速度采样率", "",
             "关闭|12.5 Hz|26 Hz|52 Hz|104 Hz|208 Hz|416 Hz|833 Hz|1660 Hz|3330 Hz|6660 Hz|1.6 Hz", 0, 11, 0x3A, 0x39,
             0),
    PARAM_U8(16, "gyroOdr", "角速度采样率", "",
             "关闭|12.5 Hz|26 Hz|52 Hz|104 Hz|208 Hz|416 Hz|833 Hz|1660 Hz|3330 Hz|6660 Hz", 0, 10, 0x3C, 0x3B, 0),
    {16, "accTh", "加速度阈值", "mg x32", "", 0, 255, ParamFormat::SixAxis, 0xE4, 0xE3, 0, 0},
    {16, "gyroTh", "角速度阈值", "dps", "", 0, 255, ParamFormat::SixAxis, 0xE4, 0xE3, 1, 0},
    PARAM_U8(16, "report", "事件源", "", "bits:加速度|角速度|温度", 0, 7, 0xE2, 0xE1, 0),
    PARAM_PAIR8(16, "tempLo", "温度下限", "C", "", 0, 254, 0xE6, 0xE5, 0, 0),
    PARAM_PAIR8(16, "tempHi", "温度上限", "C", "", 1, 255, 0xE6, 0xE5, 1, 0),
    PARAM_U8(17, "report", "照度事件上报", "", "关|开", 0, 1, 0xE2, 0xE1, 0),
    PARAM_U8(17, "intEn", "阈值测量", "", "关|开", 0, 1, 0x32, 0x31, 0),
    PARAM_U8(17, "gain", "增益", "", "1x|3x|6x|9x|18x", 0, 4, 0x36, 0x35, 0),
    PARAM_U8(17, "res", "分辨率", "", "20 位 / 400 ms|19 位 / 200 ms|18 位 / 100 ms|17 位 / 50 ms|16 位 / 25 ms", 0, 4,
             0x38, 0x37, 0),
    PARAM_U8(17, "rate", "采样间隔", "", "25 ms|50 ms|100 ms|500 ms|1000 ms|2000 ms", 0, 5, 0x3A, 0x39, 0),
    PARAM_PAIR32(17, "luxLo", "照度下限", "lux", "", 0, 2516579, 0x34, 0x33, 0, kParamHighFirst),
    PARAM_PAIR32(17, "luxHi", "照度上限", "lux", "", 1, 2516580, 0x34, 0x33, 1, kParamHighFirst),
};

#undef PARAM_U8
#undef PARAM_U16
#undef PARAM_PAIR8
#undef PARAM_PAIR16
#undef PARAM_PAIR32
#undef SERVO_MODE
#undef SERVO_DUTY

bool paramApplies(const ParamDescriptor& param, uint16_t type)
{
    // Mono/RGB have a matrix display, not the common indicator LED.
    if (param.type == 0 && isDisplayType(type)) return false;
    return param.type == 0 || param.type == type;
}

const ParamDescriptor* findParam(uint16_t type, const std::string& key)
{
    for (const ParamDescriptor& param : kChainParams) {
        if (paramApplies(param, type) && key == param.key) return &param;
    }
    return nullptr;
}

void appendLe16(std::vector<uint8_t>& data, int32_t value)
{
    data.push_back(static_cast<uint8_t>(value & 0xFF));
    data.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
}

void appendLe32(std::vector<uint8_t>& data, int32_t value)
{
    const uint32_t raw = static_cast<uint32_t>(value);
    data.push_back(static_cast<uint8_t>(raw & 0xFF));
    data.push_back(static_cast<uint8_t>((raw >> 8) & 0xFF));
    data.push_back(static_cast<uint8_t>((raw >> 16) & 0xFF));
    data.push_back(static_cast<uint8_t>((raw >> 24) & 0xFF));
}

std::string formatColor(uint8_t r, uint8_t g, uint8_t b)
{
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", r, g, b);
    return buf;
}

int jsonBoolean(const Json& value, bool fallback)
{
    if (value.isBool()) return value.asBool() ? 1 : 0;
    if (value.isNumber()) return value.asInt() ? 1 : 0;
    return fallback ? 1 : 0;
}

class ChainDriver : public PortDriver {
public:
    ChainDriver(uart_port_t uart, gpio_num_t tx, gpio_num_t rx, int baud) : uart_(uart), baud_(baud > 0 ? baud : 115200)
    {
        uart_config_t config = {};
        config.baud_rate     = baud_;
        config.data_bits     = UART_DATA_8_BITS;
        config.parity        = UART_PARITY_DISABLE;
        config.stop_bits     = UART_STOP_BITS_1;
        config.flow_ctrl     = UART_HW_FLOWCTRL_DISABLE;
        config.source_clk    = UART_SCLK_DEFAULT;
        ready_               = uart_driver_install(uart_, 2048, 0, 0, nullptr, 0) == ESP_OK &&
                 uart_param_config(uart_, &config) == ESP_OK &&
                 uart_set_pin(uart_, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(50));
        uart_flush_input(uart_);
    }

    ~ChainDriver() override
    {
        if (ready_) uart_driver_delete(uart_);
    }

    Json metrics() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const int64_t now = nowMs();
        Json json         = Json::object();
        json["ready"]     = Json::boolean(ready_);
        json["now_ms"]    = Json::number(static_cast<double>(now));
        if (!ready_) return json;

        drainIncoming();

        ChainFrame enumeration;
        enumeration.index = kChainEnumIndex;
        enumeration.cmd   = kChainCmdEnum;
        enumeration.data  = {0};
        ChainFrame response;
        int count = 0;
        if (transact(enumeration, response, 80) && !response.data.empty()) count = response.data[0];
        count = std::clamp(count, 0, kMaxDevices);

        if (count != enumeratedCount_) {
            enumeratedCount_ = count;
            for (auto& item : memory_) {
                item.second.staticValid = false;
                item.second.staticAtMs  = 0;
            }
        }

        Json devices = Json::array();
        for (int id = 1; id <= count; ++id) {
            const uint8_t index = static_cast<uint8_t>(id);
            DeviceMemory& mem   = memory_[index];
            refreshStatic(index, mem);

            Json device          = Json::object();
            device["index"]      = Json::number(id);
            device["type"]       = Json::number(mem.type);
            device["name"]       = Json::string(chainTypeName(mem.type));
            device["firmware"]   = Json::number(mem.firmware);
            device["brightness"] = Json::number(mem.brightness);
            if (!isDisplayType(mem.type)) device["color"] = Json::string(formatColor(mem.r, mem.g, mem.b));

            decode(index, mem, device);
            device["online"] = Json::boolean(mem.online);

            Json events = Json::array();
            for (const ChainEvent& event : mem.events) {
                Json item     = Json::object();
                item["ts_ms"] = Json::number(static_cast<double>(event.tsMs));
                item["key"]   = Json::string(chainEventKey(mem.type, event.raw));
                item["value"] = Json::number(event.raw & 0xFF);
                item["raw"]   = Json::number(event.raw);
                events.push(std::move(item));
            }
            device["events"] = std::move(events);
            devices.push(std::move(device));
        }
        json["devices"] = std::move(devices);
        return json;
    }

    esp_err_t action(const Json& request, Json& response, std::string& error) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready_) {
            error = "Chain 串口未就绪";
            return ESP_FAIL;
        }
        const std::string name = request["action"].asString(request["name"].asString("command"));
        const uint8_t index    = static_cast<uint8_t>(std::clamp(request["index"].asInt(1), 1, kMaxDevices));

        if (name == "clear_events") {
            memory_[index].events.clear();
            response["cleared"] = Json::boolean(true);
            return ESP_OK;
        }

        DeviceMemory& mem = memory_[index];
        if (mem.type == 0) {
            mem.type = readU16(index, kChainCmdGetType, 40);
            if (mem.type != 0) mem.staticValid = false;
        }

        if (name == "params") return readParams(index, mem.type, response, error);
        if (name == "param") return writeParamAction(index, mem.type, request, response, error);
        if (name == "display") return displayAction(index, mem.type, request, response, error);

        ChainFrame frame;
        frame.index = index;
        if (name == "rgb") {
            if (isDisplayType(mem.type)) {
                error =
                    std::string(displayName(mem.type)) + " 没有指示灯；请使用 display 的 buffer/pixel/char/scroll 操作";
                return ESP_ERR_NOT_SUPPORTED;
            }
            uint8_t r = static_cast<uint8_t>(request["r"].asInt(0));
            uint8_t g = static_cast<uint8_t>(request["g"].asInt(0));
            uint8_t b = static_cast<uint8_t>(request["b"].asInt(0));
            if (request.find("color") != nullptr) parseColor(request["color"].asString(), r, g, b);
            const uint8_t led = static_cast<uint8_t>(std::clamp(request["led"].asInt(0), 0, 32));
            frame.cmd         = kChainCmdSetRgb;
            frame.data        = {led, 1, r, g, b};
            if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;
            mem.r = r;
            mem.g = g;
            mem.b = b;
            return ESP_OK;
        }

        if (name == "brightness") {
            if (isDisplayType(mem.type)) {
                error = std::string(displayName(mem.type)) + " 没有指示灯；显示亮度请使用 display op=brightness";
                return ESP_ERR_NOT_SUPPORTED;
            }
            const uint8_t value = static_cast<uint8_t>(std::clamp(request["value"].asInt(50), 0, 100));
            const uint8_t save  = static_cast<uint8_t>(request["save"].asBool(false) ? 1 : 0);
            frame.cmd           = kChainCmdSetBrightness;
            frame.data          = {value, save};
            if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;
            mem.brightness = value;
            return ESP_OK;
        }

        if (name == "reset") {
            frame.cmd = 0x13;  // Chain Encoder: reset value.
            return transactFrame(frame, response, error) ? ESP_OK : ESP_ERR_TIMEOUT;
        }

        if (name == "direction") {
            const uint8_t direction = static_cast<uint8_t>(jsonBoolean(request["value"], false));
            const uint8_t save      = static_cast<uint8_t>(request["save"].asBool(false) ? 1 : 0);
            if (mem.type == 0x0001) {
                frame.cmd = 0x15;  // Encoder SET AB status.
            } else if (mem.type == 0x0002) {
                frame.cmd = 0x32;  // Angle SET clockwise status.
            } else if (mem.type == 0x0007) {
                frame.cmd = 0x32;  // Switch SET down/up status.
            } else {
                error = "该 Chain 设备没有方向设置";
                return ESP_ERR_NOT_SUPPORTED;
            }
            frame.data = {direction, save};
            if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;
            mem.direction = direction;
            return ESP_OK;
        }

        if (name == "buzzer" || name == "tone") {
            // Manual mode is required before frequency, duty and on/off commands.
            frame.cmd  = 0x30;
            frame.data = {1};
            if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;

            if (request.find("freq") != nullptr) {
                const uint16_t freq = static_cast<uint16_t>(std::clamp(request["freq"].asInt(1000), 100, 10000));
                frame.cmd           = 0x33;
                frame.data          = {static_cast<uint8_t>(freq & 0xFF), static_cast<uint8_t>(freq >> 8)};
                if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;
            }
            if (request.find("duty") != nullptr) {
                const uint8_t duty = static_cast<uint8_t>(std::clamp(request["duty"].asInt(50), 0, 100));
                frame.cmd          = 0x35;
                frame.data         = {duty};
                if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;
            }
            if (request.find("on") != nullptr || name == "tone") {
                const int on = name == "tone" ? 1 : jsonBoolean(request["on"], false);
                frame.cmd    = 0x37;
                frame.data   = {static_cast<uint8_t>(on)};
                if (!transactFrame(frame, response, error)) return ESP_ERR_TIMEOUT;
            }
            return ESP_OK;
        }

        if (name == "command") {
            frame.cmd = static_cast<uint8_t>(request["cmd"].asInt());
            if (const Json* data = request.find("data"); data != nullptr && data->isArray()) {
                for (const Json& item : data->items()) frame.data.push_back(static_cast<uint8_t>(item.asInt()));
            } else if (request.find("hex") != nullptr && !parseHex(request["hex"].asString(), frame.data)) {
                error = "hex 格式不正确";
                return ESP_ERR_INVALID_ARG;
            }
            return transactFrame(frame, response, error) ? ESP_OK : ESP_ERR_TIMEOUT;
        }

        error = "Chain 不支持该操作";
        return ESP_ERR_NOT_SUPPORTED;
    }

private:
    int packetTimeout(uint8_t index, size_t requestBytes, size_t responseBytes) const
    {
        const uint64_t bits = static_cast<uint64_t>(requestBytes + responseBytes) * index * 10 * 1000;
        return 100 + static_cast<int>((bits + static_cast<uint64_t>(baud_) - 1) / static_cast<uint64_t>(baud_));
    }

    esp_err_t writeDisplayCommand(uint8_t index, uint8_t cmd, const std::vector<uint8_t>& data, int timeoutMs,
                                  const char* label, std::string& error)
    {
        ChainFrame reply;
        if (!exchange(index, cmd, data, reply, timeoutMs)) {
            error = std::string(label) + "失败：设备无应答";
            return ESP_ERR_TIMEOUT;
        }
        if (reply.data.empty() || reply.data[0] != 1) {
            error = std::string(label) + "失败：设备返回错误";
            return ESP_FAIL;
        }
        return ESP_OK;
    }

    bool readDisplayByte(uint8_t index, uint8_t cmd, int& value, std::string& error)
    {
        ChainFrame reply;
        if (!exchange(index, cmd, {}, reply, packetTimeout(index, 9, 10))) {
            error = "读取显示状态失败：设备无应答";
            return false;
        }
        if (reply.data.empty()) {
            error = "读取显示状态失败：返回数据不完整";
            return false;
        }
        value = reply.data[0];
        return true;
    }

    bool readDisplay(uint8_t index, uint16_t type, Json& display, std::string& error)
    {
        const bool rgb = type == kChainTypeRgb;
        int mode = 0, brightness = 0, rotation = 0;
        if (!readDisplayByte(index, kDisplayGetMode, mode, error) ||
            !readDisplayByte(index, kDisplayGetBrightness, brightness, error) ||
            !readDisplayByte(index, kDisplayGetRotation, rotation, error)) {
            return false;
        }

        Json pixels = Json::array();
        ChainFrame reply;
        if (rgb) {
            if (!exchange(index, kDisplayGetBuffer, {}, reply, packetTimeout(index, 9, 137))) {
                error = "读取 RGB 显示缓冲区失败：设备无应答";
                return false;
            }
            if (reply.data.size() < 128) {
                error = "读取 RGB 显示缓冲区失败：返回数据不完整";
                return false;
            }
            for (size_t i = 0; i < 64; ++i) pixels.push(Json::number(readU16LE(reply.data, i * 2)));
        } else {
            if (!exchange(index, kDisplayGetBuffer, {}, reply, packetTimeout(index, 9, 17))) {
                error = "读取 Mono 显示缓冲区失败：设备无应答";
                return false;
            }
            if (reply.data.size() < 8) {
                error = "读取 Mono 显示缓冲区失败：返回数据不完整";
                return false;
            }
            for (size_t p = 0; p < 64; ++p) {
                pixels.push(Json::number((reply.data[p / 8] >> (p % 8)) & 1));
            }
        }

        const size_t scrollResponseBytes = (rgb ? 15 : 13) + kChainScrollTextMaxLength;
        if (!exchange(index, kDisplayGetScroll, {}, reply, packetTimeout(index, 9, scrollResponseBytes))) {
            error = "读取滚动文字参数失败：设备无应答";
            return false;
        }
        const size_t scrollHeader = rgb ? 5 : 3;
        if (reply.data.size() < scrollHeader + 1) {
            error = "读取滚动文字参数失败：返回数据不完整";
            return false;
        }
        const uint8_t packed    = reply.data[0];
        const uint16_t interval = readU16LE(reply.data, 1);
        const uint8_t length    = reply.data[scrollHeader];
        if (length > kChainScrollTextMaxLength || reply.data.size() < scrollHeader + 1 + length) {
            error = "读取滚动文字参数失败：文本长度无效";
            return false;
        }
        std::string text(reply.data.begin() + static_cast<std::ptrdiff_t>(scrollHeader + 1),
                         reply.data.begin() + static_cast<std::ptrdiff_t>(scrollHeader + 1 + length));

        ChainFrame stateReply;
        if (!exchange(index, kDisplayGetScrollState, {}, stateReply, packetTimeout(index, 9, 10))) {
            error = "读取滚动文字运行状态失败：设备无应答";
            return false;
        }
        if (stateReply.data.empty() || stateReply.data[0] > 2) {
            error = "读取滚动文字运行状态失败：返回数据无效";
            return false;
        }

        display               = Json::object();
        display["mode"]       = Json::number(mode);
        display["brightness"] = Json::number(brightness);
        display["rotation"]   = Json::number(rotation);
        display["pixels"]     = std::move(pixels);
        Json scroll           = Json::object();
        scroll["text"]        = Json::string(text);
        scroll["dir"]         = Json::number((packed >> 4) & 0x0F);
        scroll["mode"]        = Json::number(packed & 0x0F);
        scroll["interval_ms"] = Json::number(interval);
        if (rgb) scroll["color"] = Json::number(readU16LE(reply.data, 3));
        scroll["running"] = Json::boolean(stateReply.data[0] == 0);
        display["scroll"] = std::move(scroll);
        return true;
    }

    esp_err_t displayAction(uint8_t index, uint16_t type, const Json& request, Json& response, std::string& error)
    {
        if (!isDisplayType(type)) {
            error = "该 Chain 设备没有矩阵显示屏";
            return ESP_ERR_NOT_SUPPORTED;
        }
        const bool rgb       = type == kChainTypeRgb;
        const std::string op = request["op"].asString("read");
        if (op == "read") {
            if (!readDisplay(index, type, response, error)) return ESP_FAIL;
            return ESP_OK;
        }

        std::vector<uint8_t> data;
        uint8_t cmd   = 0;
        int timeoutMs = packetTimeout(index, 9, 10);
        std::string label;
        bool autoPixelMode  = false;
        bool autoScrollMode = false;

        if (op == "mode" || op == "brightness" || op == "rotation") {
            int value = request["value"].asInt(-1);
            if (op == "brightness") value = request.find("value") != nullptr ? value : request["brightness"].asInt(-1);
            if (op == "rotation") value = request.find("value") != nullptr ? value : request["rotate"].asInt(-1);
            int min = 0;
            int max = 0;
            if (op == "mode") {
                max   = 1;
                cmd   = kDisplaySetMode;
                label = "设置显示模式";
            } else if (op == "brightness") {
                max   = rgb ? 100 : 7;
                cmd   = kDisplaySetBrightness;
                label = "设置显示亮度";
            } else {
                max   = 3;
                cmd   = kDisplaySetRotation;
                label = "设置显示旋转";
            }
            if (value < min || value > max) {
                error = label + "超出范围";
                return ESP_ERR_INVALID_ARG;
            }
            data = {static_cast<uint8_t>(value)};
            if (op != "mode") data.push_back(0);  // Do not persist display settings to flash.
        } else if (op == "buffer") {
            const Json* pixels = request.find("pixels");
            if (pixels == nullptr || !pixels->isArray() || pixels->items().size() != 64) {
                error = "pixels 必须是 64 个像素值";
                return ESP_ERR_INVALID_ARG;
            }
            if (rgb) {
                for (const Json& value : pixels->items()) {
                    const int color = value.asInt(-1);
                    if (!value.isNumber() || color < 0 || color > 65535) {
                        error = "RGB 像素必须是 0-65535 的 RGB565 整数";
                        return ESP_ERR_INVALID_ARG;
                    }
                    appendLe16(data, color);
                }
            } else {
                uint8_t rows[8] = {};
                for (size_t p = 0; p < 64; ++p) {
                    const Json& value = pixels->items()[p];
                    const int on      = value.asInt(-1);
                    if (!value.isNumber() || (on != 0 && on != 1)) {
                        error = "Mono 像素必须是 0 或 1";
                        return ESP_ERR_INVALID_ARG;
                    }
                    if (on != 0) rows[p / 8] |= static_cast<uint8_t>(1U << (p % 8));
                }
                data.assign(rows, rows + 8);
            }
            cmd           = kDisplaySetBuffer;
            label         = "写入显示缓冲区";
            autoPixelMode = true;
        } else if (op == "pixel") {
            const int x     = request["x"].asInt(-1);
            const int y     = request["y"].asInt(-1);
            const int color = request["color"].asInt(-1);
            if (x < 0 || x > 7 || y < 0 || y > 7) {
                error = "pixel 的 x/y 必须在 0-7";
                return ESP_ERR_INVALID_ARG;
            }
            const uint8_t coord = static_cast<uint8_t>(((x & 0x07) << 3) | (y & 0x07));
            if (rgb) {
                if (color < 0 || color > 65535) {
                    error = "RGB pixel 的 color 必须是 0-65535 的 RGB565 整数";
                    return ESP_ERR_INVALID_ARG;
                }
                data = {1, coord, static_cast<uint8_t>(color & 0xFF), static_cast<uint8_t>((color >> 8) & 0xFF)};
            } else {
                if (color != 0 && color != 1) {
                    error = "Mono pixel 的 color 必须是 0 或 1";
                    return ESP_ERR_INVALID_ARG;
                }
                data = {1, static_cast<uint8_t>(coord | (color != 0 ? 0x40 : 0))};
            }
            cmd           = kDisplaySetPixel;
            label         = "设置显示像素";
            autoPixelMode = true;
        } else if (op == "char") {
            const Json* chNode = request.find("ch");
            int ch             = -1;
            if (chNode != nullptr && chNode->isString()) {
                const std::string text = chNode->asString();
                if (text.size() == 1) ch = static_cast<uint8_t>(text[0]);
            } else if (chNode != nullptr && chNode->isNumber()) {
                ch = chNode->asInt(-1);
            }
            const int x     = request["x"].asInt(-1);
            const int y     = request["y"].asInt(-1);
            const int color = request["color"].asInt(-1);
            if (ch < 0 || ch > 255 || x < 0 || x > 7 || y < 0 || y > 7) {
                error = "char 需要单字节 ch 和 0-7 的 x/y";
                return ESP_ERR_INVALID_ARG;
            }
            const uint8_t coord = static_cast<uint8_t>(((x & 0x07) << 4) | (y & 0x07));
            data                = {static_cast<uint8_t>(ch), coord};
            if (rgb) {
                if (color < 0 || color > 65535) {
                    error = "RGB char 的 color 必须是 0-65535 的 RGB565 整数";
                    return ESP_ERR_INVALID_ARG;
                }
                appendLe16(data, color);
            } else if (color != 0 && color != 1) {
                error = "Mono char 的 color 必须是 0 或 1";
                return ESP_ERR_INVALID_ARG;
            }
            cmd           = kDisplaySetChar;
            label         = "写入显示字符";
            autoPixelMode = true;
        } else if (op == "scroll") {
            const std::string text = request["text"].asString();
            const int dir          = request["dir"].asInt(-1);
            const int mode         = request["mode"].asInt(-1);
            const int interval     = request.find("interval_ms") != nullptr ? request["interval_ms"].asInt(-1)
                                                                            : request["interval"].asInt(-1);
            if (!validScrollText(text)) {
                error = "text 必须是 1-32 个可打印 ASCII 字符";
                return ESP_ERR_INVALID_ARG;
            }
            if (dir < 0 || dir > 3 || mode < 0 || mode > 2 || interval < 0 || interval > 65535) {
                error = "scroll 的 dir/mode/interval_ms 超出范围";
                return ESP_ERR_INVALID_ARG;
            }
            data = {static_cast<uint8_t>((dir << 4) | mode), static_cast<uint8_t>(interval & 0xFF),
                    static_cast<uint8_t>((interval >> 8) & 0xFF)};
            if (rgb) {
                const int color = request["color"].asInt(0);
                if (color < 0 || color > 65535) {
                    error = "RGB scroll 的 color 必须是 0-65535 的 RGB565 整数";
                    return ESP_ERR_INVALID_ARG;
                }
                appendLe16(data, color);
            }
            data.push_back(static_cast<uint8_t>(text.size()));
            data.insert(data.end(), text.begin(), text.end());
            cmd            = kDisplaySetScroll;
            label          = "设置滚动文字";
            autoScrollMode = true;
            timeoutMs      = packetTimeout(index, 9 + data.size(), 10);
        } else if (op == "scroll_state") {
            uint8_t state = jsonBoolean(request["running"], true) ? 0 : 1;
            if (request.find("state") != nullptr) {
                const int requested = request["state"].asInt(-1);
                if (requested < 0 || requested > 2) {
                    error = "scroll_state 的 state 必须在 0-2";
                    return ESP_ERR_INVALID_ARG;
                }
                state = static_cast<uint8_t>(requested);
            }
            data  = {state};
            cmd   = kDisplaySetScrollState;
            label = "设置滚动文字运行状态";
        } else if (op == "clear") {
            cmd   = kDisplayClear;
            label = "清空显示屏";
        } else {
            error = "不支持的 display 操作";
            return ESP_ERR_NOT_SUPPORTED;
        }

        if (autoPixelMode) {
            const esp_err_t err =
                writeDisplayCommand(index, kDisplaySetMode, {0}, packetTimeout(index, 10, 10), "切换到像素模式", error);
            if (err != ESP_OK) return err;
        } else if (autoScrollMode) {
            const esp_err_t err = writeDisplayCommand(index, kDisplaySetMode, {1}, packetTimeout(index, 10, 10),
                                                      "切换到滚动文字模式", error);
            if (err != ESP_OK) return err;
        }

        timeoutMs           = packetTimeout(index, 9 + data.size(), 10);
        const esp_err_t err = writeDisplayCommand(index, cmd, data, timeoutMs, label.c_str(), error);
        if (err != ESP_OK) return err;
        if (!readDisplay(index, type, response, error)) {
            error = "显示已写入，但刷新显示状态失败：" + error;
            return ESP_FAIL;
        }
        return ESP_OK;
    }

    bool exchange(uint8_t index, uint8_t cmd, const std::vector<uint8_t>& data, ChainFrame& reply,
                  int timeoutMs = kRequestTimeoutMs)
    {
        ChainFrame request;
        request.index = index;
        request.cmd   = cmd;
        request.data  = data;
        return transact(request, reply, timeoutMs);
    }

    bool readPairValues(const ParamDescriptor& param, uint8_t index, int32_t& low, int32_t& high)
    {
        ChainFrame reply;
        if (!exchange(index, param.getCmd, {}, reply)) return false;
        if (param.format == ParamFormat::PairU8) {
            if (reply.data.size() < 2) return false;
            if ((param.flags & kParamHighFirst) != 0) {
                high = static_cast<int32_t>(reply.data[0]);
                low  = static_cast<int32_t>(reply.data[1]);
            } else {
                low  = static_cast<int32_t>(reply.data[0]);
                high = static_cast<int32_t>(reply.data[1]);
            }
            return true;
        }
        if (param.format == ParamFormat::PairU16) {
            if (reply.data.size() < 4) return false;
            if ((param.flags & kParamHighFirst) != 0) {
                high = static_cast<int32_t>(readU16LE(reply.data, 0));
                low  = static_cast<int32_t>(readU16LE(reply.data, 2));
            } else {
                low  = static_cast<int32_t>(readU16LE(reply.data, 0));
                high = static_cast<int32_t>(readU16LE(reply.data, 2));
            }
            return true;
        }
        if (reply.data.size() < 8) return false;
        if ((param.flags & kParamHighFirst) != 0) {
            high = readI32LE(reply.data, 0);
            low  = readI32LE(reply.data, 4);
        } else {
            low  = readI32LE(reply.data, 0);
            high = readI32LE(reply.data, 4);
        }
        return true;
    }

    bool readParamValue(const ParamDescriptor& param, uint8_t index, int32_t& value)
    {
        ChainFrame reply;
        switch (param.format) {
            case ParamFormat::U8:
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.empty()) return false;
                value = reply.data[0];
                return true;
            case ParamFormat::U16:
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 2) return false;
                value = readU16LE(reply.data, 0);
                return true;
            case ParamFormat::PairU8:
            case ParamFormat::PairU16:
            case ParamFormat::PairI32:
            case ParamFormat::PairU32: {
                int32_t low = 0, high = 0;
                if (!readPairValues(param, index, low, high)) return false;
                value = param.arg == 0 ? low : high;
                return true;
            }
            case ParamFormat::ButtonTime:
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 2) return false;
                value = reply.data[param.arg == 0 ? 0 : 1];
                return true;
            case ParamFormat::WorkMode:
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 2) return false;
                value = reply.data[param.arg == 1 ? 0 : 1];
                return true;
            case ParamFormat::OutputLevel:
                if (!exchange(index, param.getCmd, {param.arg}, reply) || reply.data.size() < 2 || reply.data[0] != 1) {
                    return false;
                }
                value = reply.data[1];
                return true;
            case ParamFormat::EnvTemp:
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 3) return false;
                value = reply.data[param.arg];
                return true;
            case ParamFormat::SixAxis:
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 2) return false;
                value = reply.data[param.arg == 0 ? 0 : 1];
                return true;
            case ParamFormat::ServoMode:
            case ParamFormat::ServoDuty:
                if (!exchange(index, param.getCmd, {param.arg}, reply) || reply.data.size() < 2 || reply.data[0] != 1) {
                    return false;
                }
                value = reply.data[1];
                return true;
            case ParamFormat::ServoFreq:
                if (!exchange(index, param.getCmd, {param.arg}, reply) || reply.data.size() < 3 || reply.data[0] != 1) {
                    return false;
                }
                value = readU16LE(reply.data, 1);
                return true;
            case ParamFormat::Rgb24:
                if (!exchange(index, param.getCmd, {0, 1}, reply) || reply.data.size() < 4 || reply.data[0] != 1) {
                    return false;
                }
                value = (static_cast<int32_t>(reply.data[1]) << 16) | (static_cast<int32_t>(reply.data[2]) << 8) |
                        static_cast<int32_t>(reply.data[3]);
                return true;
        }
        return false;
    }

    esp_err_t sendParamWrite(uint8_t index, uint8_t cmd, const std::vector<uint8_t>& data, std::string& error)
    {
        ChainFrame reply;
        if (!exchange(index, cmd, data, reply)) {
            error = "Chain 设备无应答";
            return ESP_ERR_TIMEOUT;
        }
        if (reply.data.empty() || reply.data[0] != 1) {
            error = "参数写入失败";
            return ESP_FAIL;
        }
        return ESP_OK;
    }

    esp_err_t writeParamValue(const ParamDescriptor& param, uint8_t index, int32_t value, std::string& error)
    {
        std::vector<uint8_t> data;
        switch (param.format) {
            case ParamFormat::U8:
                data.push_back(static_cast<uint8_t>(value));
                break;
            case ParamFormat::U16:
                appendLe16(data, value);
                break;
            case ParamFormat::PairU8:
            case ParamFormat::PairU16:
            case ParamFormat::PairI32:
            case ParamFormat::PairU32: {
                int32_t low = 0, high = 0;
                if (!readPairValues(param, index, low, high)) {
                    error = "读取参数失败";
                    return ESP_FAIL;
                }
                if (param.arg == 0) {
                    low = value;
                } else {
                    high = value;
                }
                if (low >= high) {
                    error = "下限必须小于上限";
                    return ESP_ERR_INVALID_ARG;
                }
                if (param.format == ParamFormat::PairU8) {
                    if ((param.flags & kParamHighFirst) != 0) {
                        data = {static_cast<uint8_t>(high), static_cast<uint8_t>(low)};
                    } else {
                        data = {static_cast<uint8_t>(low), static_cast<uint8_t>(high)};
                    }
                } else if (param.format == ParamFormat::PairU16) {
                    if ((param.flags & kParamHighFirst) != 0) {
                        appendLe16(data, high);
                        appendLe16(data, low);
                    } else {
                        appendLe16(data, low);
                        appendLe16(data, high);
                    }
                } else {
                    if ((param.flags & kParamHighFirst) != 0) {
                        appendLe32(data, high);
                        appendLe32(data, low);
                    } else {
                        appendLe32(data, low);
                        appendLe32(data, high);
                    }
                }
                break;
            }
            case ParamFormat::ButtonTime: {
                ChainFrame reply;
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 2) {
                    error = "读取参数失败";
                    return ESP_FAIL;
                }
                data                         = {reply.data[0], reply.data[1]};
                data[param.arg == 0 ? 0 : 1] = static_cast<uint8_t>(value);
                break;
            }
            case ParamFormat::WorkMode:
                if (value == 1) {
                    data = {param.arg, 0, 2};
                } else if (value == 2) {
                    data = {param.arg, 2};
                } else if (value == 3) {
                    data = {param.arg, 2, 2};
                } else if (value == 4) {
                    data = {param.arg};
                } else {
                    error = "方向参数超出范围";
                    return ESP_ERR_INVALID_ARG;
                }
                break;
            case ParamFormat::OutputLevel:
                data = {param.arg, static_cast<uint8_t>(value)};
                break;
            case ParamFormat::EnvTemp: {
                ChainFrame reply;
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 3) {
                    error = "读取参数失败";
                    return ESP_FAIL;
                }
                data = {reply.data[0], reply.data[1], reply.data[2]};
                if (param.arg == 1 || param.arg == 2) {
                    data[1] = param.arg == 1 ? static_cast<uint8_t>(value) : data[1];
                    data[2] = param.arg == 2 ? static_cast<uint8_t>(value) : data[2];
                } else {
                    data[0] = static_cast<uint8_t>(value);
                }
                if (data[1] >= data[2]) {
                    error = "温度下限必须小于上限";
                    return ESP_ERR_INVALID_ARG;
                }
                break;
            }
            case ParamFormat::SixAxis: {
                ChainFrame reply;
                if (!exchange(index, param.getCmd, {}, reply) || reply.data.size() < 2) {
                    error = "读取参数失败";
                    return ESP_FAIL;
                }
                data                         = {reply.data[0], reply.data[1]};
                data[param.arg == 0 ? 0 : 1] = static_cast<uint8_t>(value);
                break;
            }
            case ParamFormat::ServoMode:
            case ParamFormat::ServoDuty:
                data = {param.arg, static_cast<uint8_t>(value)};
                break;
            case ParamFormat::ServoFreq:
                data = {param.arg};
                appendLe16(data, value);
                break;
            case ParamFormat::Rgb24:
                data = {0, 1, static_cast<uint8_t>((value >> 16) & 0xFF), static_cast<uint8_t>((value >> 8) & 0xFF),
                        static_cast<uint8_t>(value & 0xFF)};
                break;
        }
        if ((param.flags & kParamSaveFlash) != 0) data.push_back(0);
        return sendParamWrite(index, param.setCmd, data, error);
    }

    esp_err_t readParams(uint8_t index, uint16_t type, Json& response, std::string& error)
    {
        if (type < 1 || type > 17) {
            error = "无法识别 Chain 设备类型";
            return ESP_ERR_INVALID_STATE;
        }
        Json params = Json::array();
        for (const ParamDescriptor& param : kChainParams) {
            if (!paramApplies(param, type)) continue;
            Json item       = Json::object();
            item["key"]     = Json::string(param.key);
            item["label"]   = Json::string(param.label);
            item["unit"]    = Json::string(param.unit);
            item["options"] = Json::string(param.options);
            item["min"]     = Json::number(param.min);
            item["max"]     = Json::number(param.max);
            int32_t value   = 0;
            if (readParamValue(param, index, value)) {
                item["value"] = Json::number(value);
            } else {
                item["value"] = Json();
                item["error"] = Json::string("读取失败");
            }
            params.push(std::move(item));
        }
        response["params"] = std::move(params);
        return ESP_OK;
    }

    esp_err_t writeParamAction(uint8_t index, uint16_t type, const Json& request, Json& response, std::string& error)
    {
        if (type < 1 || type > 17) {
            error = "无法识别 Chain 设备类型";
            return ESP_ERR_INVALID_STATE;
        }
        const std::string key        = request["key"].asString();
        const ParamDescriptor* param = findParam(type, key);
        if (param == nullptr) {
            error = "未知 Chain 参数";
            return ESP_ERR_INVALID_ARG;
        }
        const Json* requested = request.find("value");
        if (requested == nullptr || !requested->isNumber()) {
            error = "参数值必须是数字";
            return ESP_ERR_INVALID_ARG;
        }
        const int32_t value = requested->asInt();
        if (value < param->min || value > param->max) {
            error = "参数值超出范围";
            return ESP_ERR_INVALID_ARG;
        }
        const esp_err_t err = writeParamValue(*param, index, value, error);
        if (err != ESP_OK) return err;
        return readParams(index, type, response, error);
    }

    bool transactFrame(const ChainFrame& frame, Json& response, std::string& error)
    {
        ChainFrame reply;
        if (!transact(frame, reply, kRequestTimeoutMs)) {
            error = "Chain 设备无应答";
            return false;
        }
        response["cmd"] = Json::number(reply.cmd);
        response["hex"] = Json::string(toHex(reply.data.data(), reply.data.size()));
        return true;
    }

    void recordEvent(uint8_t index, uint16_t raw)
    {
        DeviceMemory& mem = memory_[index];
        ChainEvent event;
        event.tsMs = nowMs();
        event.raw  = raw;
        mem.events.push_front(std::move(event));
        while (mem.events.size() > kMaxEventsPerDevice) mem.events.pop_back();
    }

    void handleUnsolicited(const ChainFrame& frame)
    {
        if (frame.cmd != kChainCmdEvent || frame.index < 1 || frame.index > kMaxDevices) return;
        const uint16_t raw = frame.data.size() >= 2
                                 ? static_cast<uint16_t>(frame.data[0] | (static_cast<uint16_t>(frame.data[1]) << 8))
                                 : static_cast<uint16_t>(frame.data.empty() ? 0 : frame.data[0]);
        recordEvent(frame.index, raw);
    }

    void drainIncoming()
    {
        uint8_t chunk[128];
        std::vector<uint8_t> buffer;
        while (true) {
            const int count = uart_read_bytes(uart_, chunk, sizeof(chunk), 0);
            if (count <= 0) break;
            buffer.insert(buffer.end(), chunk, chunk + count);
            if (buffer.size() > 1024) break;
        }
        size_t offset = 0;
        while (offset < buffer.size()) {
            const ChainDecodeResult decoded = decodeChain(buffer.data() + offset, buffer.size() - offset);
            if (decoded.status == ChainDecodeStatus::NeedMore) break;
            offset += decoded.consumed;
            if (decoded.status == ChainDecodeStatus::Ok) handleUnsolicited(decoded.frame);
        }
    }

    bool transact(const ChainFrame& request, ChainFrame& response, int timeoutMs)
    {
        drainIncoming();
        const std::vector<uint8_t> bytes = encodeChain(request);
        if (uart_write_bytes(uart_, bytes.data(), bytes.size()) < 0) return false;

        std::vector<uint8_t> buffer;
        int waited = 0;
        while (waited <= timeoutMs) {
            uint8_t chunk[64];
            const int count = uart_read_bytes(uart_, chunk, sizeof(chunk), pdMS_TO_TICKS(5));
            waited += 5;
            if (count > 0) buffer.insert(buffer.end(), chunk, chunk + count);
            size_t offset = 0;
            while (offset < buffer.size()) {
                const ChainDecodeResult decoded = decodeChain(buffer.data() + offset, buffer.size() - offset);
                if (decoded.status == ChainDecodeStatus::NeedMore) break;
                if (decoded.status == ChainDecodeStatus::Resync) {
                    offset += decoded.consumed;
                    continue;
                }
                offset += decoded.consumed;
                if (decoded.frame.index == request.index && decoded.frame.cmd == request.cmd) {
                    response = decoded.frame;
                    return true;
                }
                handleUnsolicited(decoded.frame);
            }
            if (offset > 0) buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(offset));
        }
        return false;
    }

    uint16_t readU16(uint8_t index, uint8_t cmd, int timeoutMs)
    {
        ChainFrame reply;
        if (!exchange(index, cmd, {}, reply, timeoutMs) || reply.data.size() < 2) return 0;
        return readU16LE(reply.data, 0);
    }

    int readByte(uint8_t index, uint8_t cmd, int timeoutMs = 35)
    {
        ChainFrame reply;
        if (!exchange(index, cmd, {}, reply, timeoutMs) || reply.data.empty()) return -1;
        return reply.data[0];
    }

    void readRgb(uint8_t index, DeviceMemory& mem)
    {
        ChainFrame reply;
        if (exchange(index, kChainCmdGetRgb, {0, 1}, reply, 30) && reply.data.size() >= 4 && reply.data[0] == 1) {
            mem.r = reply.data[1];
            mem.g = reply.data[2];
            mem.b = reply.data[3];
        }
    }

    void refreshStatic(uint8_t index, DeviceMemory& mem)
    {
        const int64_t now = nowMs();
        if (mem.staticValid && now - mem.staticAtMs < kStaticRefreshMs) return;
        mem.staticAtMs = now;

        const uint16_t type = readU16(index, kChainCmdGetType, 40);
        if (type == 0) {
            mem.online = false;
            return;
        }
        mem.type           = type;
        const int firmware = readByte(index, kChainCmdGetVersion, 30);
        if (firmware >= 0) mem.firmware = firmware;
        const int brightness = readByte(index, kChainCmdGetBrightness, 30);
        if (brightness >= 0) mem.brightness = std::clamp(brightness, 0, 100);
        if (!isDisplayType(type)) readRgb(index, mem);

        if (type == 0x0001 || type == 0x0002 || type == 0x0007) {
            const int direction = readByte(index, type == 0x0001 ? 0x16 : 0x33, 30);
            if (direction >= 0) mem.direction = direction;
        } else if (type == 0x000A) {
            ChainFrame reply;
            if (exchange(index, 0x33, {}, reply, 30) && reply.data.size() >= 2)
                mem.threshold = readU16LE(reply.data, 0);
        }
        mem.staticValid = true;
    }

    void decode(uint8_t index, DeviceMemory& mem, Json& device)
    {
        bool online = false;
        ChainFrame reply;
        switch (mem.type) {
            case 0x0001: {
                int16_t value = 0, increment = 0;
                if (exchange(index, 0x10, {}, reply) && reply.data.size() >= 2) {
                    value           = readI16LE(reply.data, 0);
                    device["value"] = Json::number(value);
                    online          = true;
                }
                if (exchange(index, 0x11, {}, reply) && reply.data.size() >= 2) {
                    increment           = readI16LE(reply.data, 0);
                    device["increment"] = Json::number(increment);
                    online              = true;
                }
                if (exchange(index, 0xE1, {}, reply) && !reply.data.empty()) {
                    device["button"] = Json::number(reply.data[0]);
                    online           = true;
                }
                if (mem.direction >= 0) device["direction"] = Json::number(mem.direction);
                break;
            }
            case 0x0002: {
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 2) {
                    const int adc     = readU16LE(reply.data, 0);
                    device["adc"]     = Json::number(adc);
                    device["percent"] = Json::number(std::clamp(adc * 100.0 / 4095.0, 0.0, 100.0));
                    online            = true;
                }
                if (mem.direction >= 0) device["direction"] = Json::number(mem.direction);
                break;
            }
            case 0x0003:
                if (exchange(index, 0xE1, {}, reply) && !reply.data.empty()) {
                    device["button"] = Json::number(reply.data[0]);
                    online           = true;
                }
                break;
            case 0x0004: {
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 4) {
                    device["x"] = Json::number(readU16LE(reply.data, 0));
                    device["y"] = Json::number(readU16LE(reply.data, 2));
                    online      = true;
                }
                if (exchange(index, 0x35, {}, reply) && reply.data.size() >= 2) {
                    device["x_map"] = Json::number(static_cast<int8_t>(reply.data[0]));
                    device["y_map"] = Json::number(static_cast<int8_t>(reply.data[1]));
                    online          = true;
                }
                if (exchange(index, 0xE1, {}, reply) && !reply.data.empty()) {
                    device["button"] = Json::number(reply.data[0]);
                    online           = true;
                }
                break;
            }
            case 0x0005:
                if (exchange(index, 0x50, {}, reply) && reply.data.size() >= 2) {
                    device["distance_mm"] = Json::number(readU16LE(reply.data, 0));
                    online                = true;
                }
                break;
            case 0x0006: {
                if (exchange(index, 0x70, {}, reply) && reply.data.size() >= 2) {
                    const int mode1      = reply.data[0];
                    const int mode2      = reply.data[1];
                    device["gpio1_mode"] = Json::number(mode1);
                    device["gpio2_mode"] = Json::number(mode2);
                    online               = true;
                    for (int pin = 1; pin <= 2; ++pin) {
                        const int mode           = pin == 1 ? mode1 : mode2;
                        const std::string prefix = pin == 1 ? "gpio1_" : "gpio2_";
                        if (mode == 4) {
                            ChainFrame adcReply;
                            if (exchange(index, 0x61, {static_cast<uint8_t>(pin)}, adcReply) &&
                                adcReply.data.size() >= 3 && adcReply.data[0] == 1) {
                                device[prefix + "adc"] = Json::number(readU16LE(adcReply.data, 1));
                            }
                        } else if (mode == 1 || mode == 2 || mode == 3) {
                            ChainFrame levelReply;
                            if (exchange(index, 0x41, {static_cast<uint8_t>(pin)}, levelReply) &&
                                levelReply.data.size() >= 2 && levelReply.data[0] == 1) {
                                device[prefix + "level"] = Json::number(levelReply.data[1]);
                            }
                        }
                    }
                }
                break;
            }
            case 0x0007: {
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 2) {
                    const int adc     = readU16LE(reply.data, 0);
                    device["adc"]     = Json::number(adc);
                    device["percent"] = Json::number(std::clamp(adc * 100.0 / 4095.0, 0.0, 100.0));
                    online            = true;
                }
                if (exchange(index, 0x36, {}, reply) && !reply.data.empty()) {
                    device["status"] = Json::number(reply.data[0]);
                    online           = true;
                }
                if (mem.direction >= 0) device["direction"] = Json::number(mem.direction);
                break;
            }
            case 0x0008: {
                if (exchange(index, 0xE1, {}, reply) && !reply.data.empty()) {
                    device["button"] = Json::number(reply.data[0]);
                    online           = true;
                }
                if (exchange(index, 0xE2, {}, reply) && !reply.data.empty()) {
                    device["switch"] = Json::number(reply.data[0]);
                    online           = true;
                }
                break;
            }
            case 0x0009:
                if (exchange(index, 0x37, {}, reply) && !reply.data.empty()) {
                    device["presence"] = Json::number(reply.data[0]);
                    online             = true;
                }
                break;
            case 0x000A:
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 2) {
                    device["adc"] = Json::number(readU16LE(reply.data, 0));
                    online        = true;
                }
                if (mem.threshold >= 0) device["threshold"] = Json::number(mem.threshold);
                break;
            case 0x000B: {
                if (exchange(index, 0x34, {}, reply) && reply.data.size() >= 2) {
                    device["freq"] = Json::number(readU16LE(reply.data, 0));
                    online         = true;
                }
                if (exchange(index, 0x36, {}, reply) && !reply.data.empty()) {
                    device["duty"] = Json::number(reply.data[0]);
                    online         = true;
                }
                if (exchange(index, 0x38, {}, reply) && !reply.data.empty()) {
                    device["on"] = Json::boolean(reply.data[0] != 0);
                    online       = true;
                }
                break;
            }
            case 0x000D:
            case 0x000E: {
                const int mode = readByte(index, 0x11, 30);
                if (mode >= 0) {
                    device["mode"] = Json::number(mode);
                    online         = true;
                }
                const int brightness = readByte(index, 0xE3, 30);
                if (brightness >= 0) {
                    mem.brightness       = brightness;
                    device["brightness"] = Json::number(brightness);
                    online               = true;
                }
                break;
            }
            case 0x000F: {
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 3) {
                    device["temperature_c"] = Json::number(readI16LE(reply.data, 0) / 100.0);
                    device["humidity"]      = Json::number(reply.data[2]);
                    online                  = true;
                }
                if (exchange(index, 0x31, {}, reply) && reply.data.size() >= 8) {
                    const int16_t temperature = readI16LE(reply.data, 0);
                    if (device.find("temperature_c") == nullptr) {
                        device["temperature_c"] = Json::number(temperature / 100.0);
                    }
                    device["pressure_hpa"] = Json::number(readU16LE(reply.data, 2) / 10.0);
                    device["altitude_m"]   = Json::number(readI32LE(reply.data, 4) / 100.0);
                    online                 = true;
                }
                break;
            }
            case 0x0010: {
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 6) {
                    device["ax"] = Json::number(readI16LE(reply.data, 0));
                    device["ay"] = Json::number(readI16LE(reply.data, 2));
                    device["az"] = Json::number(readI16LE(reply.data, 4));
                    online       = true;
                }
                if (exchange(index, 0x31, {}, reply) && reply.data.size() >= 6) {
                    device["gx"] = Json::number(readI16LE(reply.data, 0));
                    device["gy"] = Json::number(readI16LE(reply.data, 2));
                    device["gz"] = Json::number(readI16LE(reply.data, 4));
                    online       = true;
                }
                if (exchange(index, 0x34, {}, reply) && reply.data.size() >= 2) {
                    device["temperature_c"] = Json::number(readU16LE(reply.data, 0) / 100.0);
                    online                  = true;
                }
                break;
            }
            case 0x0011:
                if (exchange(index, 0x30, {}, reply) && reply.data.size() >= 4) {
                    device["lux"] = Json::number(static_cast<double>(readU32LE(reply.data, 0)));
                    online        = true;
                }
                break;
            default:
                online = mem.staticValid;
                break;
        }
        mem.online = online;
    }

    mutable std::mutex mutex_;
    uart_port_t uart_;
    int baud_            = 115200;
    bool ready_          = false;
    int enumeratedCount_ = -1;
    std::unordered_map<uint8_t, DeviceMemory> memory_;
};

}  // namespace

std::unique_ptr<PortDriver> makeChainDriver(uart_port_t uart, gpio_num_t tx, gpio_num_t rx, int baud)
{
    return std::make_unique<ChainDriver>(uart, tx, rx, baud);
}

}  // namespace hub
