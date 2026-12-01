#include "hub/device_catalog.hpp"

namespace hub {
namespace {

struct FieldDef {
    const char* key;
    const char* label;
    const char* type;
    double min;
    double max;
    double def;
    const char* unit;
    const char* options;
};

struct DeviceDef {
    const char* id;
    const char* name;
    const char* category;
    const char* bus;
    const char* mode;
    const char* support;
    int chainType;
    const uint8_t* addresses;
    int addressCount;
    const FieldDef* fields;
    int fieldCount;
    const char* metrics;
    const char* controls;
    const char* upstream;
    const char* note;
    const char* chip;
};

struct DeviceAlias {
    const char* id;
    const char* canonical;
};

const FieldDef kRgbFields[] = {
    {"count", "灯珠数量", "number", 1, 512, 8, "颗", ""},
    {"order", "颜色顺序", "enum", 0, 0, 0, "", "grb,rgb,rgbw,grbw"},
    {"brightness", "亮度", "number", 0, 255, 64, "", ""},
    {"effect", "效果", "enum", 0, 0, 0, "", "solid,rainbow,breath,chase,blink,gradient"},
    {"color", "颜色", "color", 0, 0, 0, "", ""},
    {"speed", "速度", "number", 1, 100, 30, "", ""},
};
const FieldDef kGpioInFields[] = {
    {"auto_read", "自动读取", "bool", 0, 1, 1, "", ""},
    {"pull", "上拉", "bool", 0, 1, 1, "", ""},
};
const FieldDef kGpioOutFields[] = {
    {"level_a", "A 脚电平", "bool", 0, 1, 0, "", ""},
    {"level_b", "B 脚电平", "bool", 0, 1, 0, "", ""},
};
const FieldDef kAdcFields[] = {
    {"auto_read", "自动读取", "bool", 0, 1, 1, "", ""},
    {"pull", "B 脚上拉", "bool", 0, 1, 1, "", ""},
};
const FieldDef kPwmFields[] = {
    {"pin", "使用引脚", "enum", 0, 0, 0, "", "a,b"},
    {"freq", "频率", "number", 1, 40000, 1000, "Hz", ""},
    {"duty", "占空比", "number", 0, 100, 0, "%", ""},
};
const FieldDef kServoFields[] = {
    {"pin", "使用引脚", "enum", 0, 0, 0, "", "a,b"},
    {"angle", "角度", "number", 0, 180, 90, "°", ""},
};
const FieldDef kI2cFields[] = {
    {"frequency", "时钟", "number", 10000, 400000, 100000, "Hz", ""},
    {"fast_i2c", "硬件 I2C", "bool", 0, 1, 0, "", ""},
};
const FieldDef kUartFields[] = {
    {"baud", "波特率", "number", 1200, 921600, 115200, "bps", ""},
};
const FieldDef kChainFields[] = {
    {"baud", "波特率", "number", 9600, 921600, 115200, "bps", ""},
};
const FieldDef kIntervalFields[] = {
    {"auto_read", "自动读取", "bool", 0, 1, 1, "", ""},
    {"frequency", "时钟", "number", 10000, 400000, 100000, "Hz", ""},
    {"fast_i2c", "硬件 I2C", "bool", 0, 1, 0, "", ""},
};
const FieldDef kRelay4Fields[] = {
    {"relay", "继电器位", "number", 0, 15, 0, "", ""},
};
const FieldDef kPahubFields[] = {
    {"channel", "通道", "number", 0, 5, 0, "", ""},
};
const FieldDef kAdsFields[] = {
    {"channel", "通道", "number", 0, 3, 0, "", ""},
    {"gain", "增益", "enum", 0, 0, 0, "", "2/3,1,2,4,8,16"},
};

const uint8_t kAddr44[] = {0x44};
const uint8_t kAddr76[] = {0x76, 0x77};
const uint8_t kAddr77[] = {0x77, 0x76};
const uint8_t kAddr23[] = {0x23, 0x5C};
const uint8_t kAddr62[] = {0x62};
const uint8_t kAddr58[] = {0x58};
const uint8_t kAddr43[] = {0x43};
const uint8_t kAddr41[] = {0x41};
const uint8_t kAddr26[] = {0x26};
const uint8_t kAddr70[] = {0x70};
const uint8_t kAddr48[] = {0x48};
const uint8_t kAddr38[] = {0x38};
const uint8_t kAddr51[] = {0x51};

const DeviceDef kDevices[] = {
    {"port.gpio_in", "数字输入", "port", "gpio", "gpio_in", "driver", 0, nullptr, 0, kGpioInFields, 2,
     "level_a,level_b", "read", "", "A/B 双脚实时电平", ""},
    {"port.gpio_out", "数字输出", "port", "gpio", "gpio_out", "driver", 0, nullptr, 0, kGpioOutFields, 2,
     "level_a,level_b", "write", "", "A/B 双脚独立输出", ""},
    {"port.adc", "ADC", "port", "adc", "adc", "driver", 0, nullptr, 0, kAdcFields, 2, "raw,voltage,level_b", "read", "",
     "A 脚模拟采样 + B 脚数字输入", ""},
    {"port.pwm", "PWM", "port", "pwm", "pwm", "driver", 0, nullptr, 0, kPwmFields, 3, "duty,freq,pin,gpio", "duty", "",
     "LEDC 可调频占空比", ""},
    {"port.servo", "舵机", "port", "pwm", "servo", "driver", 0, nullptr, 0, kServoFields, 2, "angle,pin,gpio", "angle",
     "", "50 Hz 标准舵机控制", ""},
    {"port.i2c", "通用 I2C 总线", "port", "i2c", "i2c", "driver", 0, nullptr, 0, kI2cFields, 2, "addresses",
     "scan,read,write", "", "原始扫描与寄存器读写", "I2C master · 地址由总线扫描"},
    {"i2c.custom", "自定义 I2C 协议", "custom", "i2c", "i2c", "protocol", 0, nullptr, 0, kI2cFields, 2, "custom,found",
     "custom", "", "可视化表格 / JSON 可编程协议", "用户协议 · 地址由配置指定"},
    {"port.uart", "通用 UART 串口", "port", "uart", "uart", "driver", 0, nullptr, 0, kUartFields, 1, "rx", "write", "",
     "A=TX B=RX 透传收发", ""},
    {"uart.custom", "自定义 UART 协议", "custom", "uart", "uart", "protocol", 0, nullptr, 0, kUartFields, 1, "custom",
     "custom", "", "定时查询帧 / 字段解析 / 自定义指令", ""},
    {"port.rgb", "RGB 灯带", "lighting", "rgb", "rgb", "driver", 0, nullptr, 0, kRgbFields, 6,
     "effect,count,brightness,color", "apply,pixels", "", "WS2812 / SK6812 灯带控制", "WS2812/SK6812 · 单线 RMT"},
    {"port.chain", "M5 Chain", "chain", "chain", "chain", "driver", 0, nullptr, 0, kChainFields, 1, "devices",
     "rgb,brightness,clear_events,command,reset,direction,buzzer", "https://github.com/m5stack/M5Chain",
     "自动枚举串联设备", "M5Chain UART · 115200 bps"},
    {"m5.unit.env3", "Unit ENV III", "sensor", "i2c", "i2c", "driver", 0, kAddr44, 1, kIntervalFields, 3,
     "temperature_c,humidity", "", "https://github.com/m5stack/M5Unit-ENV", "温度与湿度；旧 id env2/sht30 作为别名",
     "SHT30 + QMP6988 · 0x44/0x70"},
    {"m5.unit.sht4x", "Unit ENV IV", "sensor", "i2c", "i2c", "driver", 0, kAddr44, 1, kIntervalFields, 3,
     "temperature_c,humidity", "", "https://github.com/m5stack/M5Unit-ENV", "SHT4x 温湿度",
     "SHT40 + BMP280 · 0x44/0x76"},
    {"m5.unit.aht20", "AHT20 温湿度模块", "sensor", "i2c", "i2c", "driver", 0, kAddr38, 1, kIntervalFields, 3,
     "temperature_c,humidity", "", "https://github.com/m5stack/M5Unit-ENV", "AHT20 温湿度", "AHT20 · 0x38"},
    {"m5.unit.bmp280", "Unit BPS", "sensor", "i2c", "i2c", "driver", 0, kAddr76, 2, kIntervalFields, 3,
     "temperature_c,pressure_pa", "", "https://github.com/m5stack/M5Unit-ENV", "BMP280 气压", "BMP280 · 0x76/0x77"},
    {"m5.unit.envpro", "Unit ENV Pro", "sensor", "i2c", "i2c", "driver", 0, kAddr77, 2, kIntervalFields, 3,
     "temperature_c,humidity,pressure_hpa,gas_kohm", "", "https://github.com/m5stack/M5Unit-ENV",
     "BME688 温湿度、气压与气体电阻", "BME688 · 0x77/0x76"},
    {"m5.unit.spa06", "Unit 10DoF 气压", "sensor", "i2c", "i2c", "driver", 0, kAddr76, 2, kIntervalFields, 3,
     "temperature_c,pressure_hpa", "", "", "SPA06-003 气压；ID 0x0D 为 0x1x", "SPA06-003 · 0x76/0x77"},
    {"m5.unit.bh1750", "Unit DLight", "sensor", "i2c", "i2c", "driver", 0, kAddr23, 2, kIntervalFields, 3, "lux", "",
     "https://github.com/m5stack/M5Unit-LIGHT", "光照度", "BH1750 · 0x23/0x5C"},
    {"m5.unit.scd40", "Unit CO2", "sensor", "i2c", "i2c", "driver", 0, kAddr62, 1, kIntervalFields, 3,
     "co2_ppm,temperature_c,humidity", "", "https://github.com/m5stack/M5Unit-ENV", "CO2 温湿度", "SCD40 · 0x62"},
    {"m5.unit.sgp30", "Unit TVOC", "sensor", "i2c", "i2c", "driver", 0, kAddr58, 1, kIntervalFields, 3,
     "tvoc_ppb,eco2_ppm", "", "https://github.com/m5stack/M5Unit-ENV", "TVOC/eCO2，预热约 15 秒", "SGP30 · 0x58"},
    {"m5.unit.8angle", "Unit 8Angle", "input", "i2c", "i2c", "driver", 0, kAddr43, 1, kI2cFields, 2, "angle,switch,fw",
     "rgb", "https://github.com/m5stack/M5Unit-8Angle", "8 路旋钮", "STM32 · 0x43"},
    {"m5.unit.8encoder", "Unit 8Encoder", "input", "i2c", "i2c", "driver", 0, kAddr41, 1, kI2cFields, 2,
     "count,button,fw", "rgb,reset", "https://github.com/m5stack/M5Unit-8Encoder", "8 路编码器", "STM32 · 0x41"},
    {"m5.unit.4relay", "Unit 4Relay", "output", "i2c", "i2c", "driver", 0, kAddr26, 1, kRelay4Fields, 1, "relay",
     "relay", "https://github.com/m5stack/M5Unit-RELAY", "4 路继电器", "STM32 · 0x26（寄存器 0x11）"},
    {"m5.unit.pahub", "Unit PaHub", "hub", "i2c", "i2c", "driver", 0, kAddr70, 1, kPahubFields, 1, "channel",
     "channel,scan", "https://github.com/m5stack/M5Unit-HUB", "I2C 8 通道扩展", "TCA9548A · 0x70"},
    {"m5.unit.ads1115", "Unit ADC", "sensor", "i2c", "i2c", "driver", 0, kAddr48, 1, kAdsFields, 2, "raw,voltage",
     "channel,gain", "https://github.com/m5stack/M5Unit-ADC", "16-bit ADC", "ADS1115 · 0x48"},
    {"m5.unit.bm8563", "Unit RTC", "sensor", "i2c", "i2c", "driver", 0, kAddr51, 1, kI2cFields, 2, "time", "time",
     "https://github.com/m5stack/M5Unit-RTC", "实时时钟", "BM8563 · 0x51"},
};

const DeviceAlias kAliases[] = {
    {"m5.unit.env2", "m5.unit.env3"},
    {"m5.unit.sht30", "m5.unit.env3"},
};

const DeviceDef* findDeviceExact(const std::string& id)
{
    for (const DeviceDef& device : kDevices) {
        if (id == device.id) return &device;
    }
    return nullptr;
}

const DeviceDef* findDevice(const std::string& id)
{
    if (const DeviceDef* device = findDeviceExact(id)) return device;
    for (const DeviceAlias& alias : kAliases) {
        if (id == alias.id) return findDeviceExact(alias.canonical);
    }
    return nullptr;
}

std::string legacyMode(const std::string& id)
{
    if (id == "m5.unit.button" || id == "m5.unit.dual_button" || id == "m5.unit.pir" || id == "m5.unit.limit" ||
        id == "m5.unit.hall" || id == "m5.unit.laser") {
        return "gpio_in";
    }
    if (id == "m5.unit.relay" || id == "m5.unit.fan" || id == "m5.unit.vibrator") return "gpio_out";
    if (id == "m5.unit.light" || id == "m5.unit.angle" || id == "m5.unit.earth") return "adc";
    if (id == "m5.unit.buzzer") return "pwm";
    if (id == "m5.unit.hex" || id == "m5.unit.neopixel") return "rgb";
    if (id.rfind("m5.chain.", 0) == 0) return "chain";
    return {};
}

Json fieldsJson(const FieldDef* fields, int count)
{
    Json array = Json::array();
    for (int i = 0; i < count; ++i) {
        Json item     = Json::object();
        item["key"]   = Json::string(fields[i].key);
        item["label"] = Json::string(fields[i].label);
        item["type"]  = Json::string(fields[i].type);
        if (std::string(fields[i].type) == "number") {
            item["min"]     = Json::number(fields[i].min);
            item["max"]     = Json::number(fields[i].max);
            item["default"] = Json::number(fields[i].def);
        } else if (std::string(fields[i].type) == "bool") {
            item["default"] = Json::boolean(fields[i].def != 0);
        } else if (std::string(fields[i].type) == "enum") {
            item["options"] = Json::string(fields[i].options);
        } else if (std::string(fields[i].type) == "color") {
            item["default"] = Json::string("#00aaff");
        }
        if (fields[i].unit != nullptr && fields[i].unit[0] != '\0') item["unit"] = Json::string(fields[i].unit);
        array.push(std::move(item));
    }
    return array;
}

}  // namespace

Json deviceCatalogJson()
{
    Json array = Json::array();
    for (const DeviceDef& device : kDevices) {
        Json item        = Json::object();
        item["id"]       = Json::string(device.id);
        item["name"]     = Json::string(device.name);
        item["category"] = Json::string(device.category);
        item["bus"]      = Json::string(device.bus);
        item["mode"]     = Json::string(device.mode);
        item["support"]  = Json::string(device.support);
        if (device.chainType != 0) item["chain_type"] = Json::number(device.chainType);
        Json addresses = Json::array();
        for (int i = 0; i < device.addressCount; ++i) addresses.push(Json::number(device.addresses[i]));
        item["addresses"] = std::move(addresses);
        item["settings"]  = fieldsJson(device.fields, device.fieldCount);
        item["metrics"]   = Json::string(device.metrics);
        item["controls"]  = Json::string(device.controls);
        item["upstream"]  = Json::string(device.upstream == nullptr ? "" : device.upstream);
        item["note"]      = Json::string(device.note == nullptr ? "" : device.note);
        item["chip"]      = Json::string(device.chip == nullptr ? "" : device.chip);
        array.push(std::move(item));
    }
    return array;
}

bool catalogContains(const std::string& id)
{
    return id.empty() || findDevice(id) != nullptr || !legacyMode(id).empty();
}

std::string catalogMode(const std::string& id)
{
    const DeviceDef* device = findDevice(id);
    if (device != nullptr) return device->mode;
    return legacyMode(id);
}

std::string catalogSupport(const std::string& id)
{
    const DeviceDef* device = findDevice(id);
    if (device != nullptr) return device->support;
    return legacyMode(id).empty() ? "" : "driver";
}

}  // namespace hub
