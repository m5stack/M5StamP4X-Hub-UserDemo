#include "board.hpp"

#include <cstdio>

#include "esp_log.h"
#include "io_expander_iap_firmwares.h"
#include "pinmap.hpp"
#include "pmic_expander_iap_firmwares.h"

namespace hub {
namespace {
constexpr const char* TAG = "board";
}

esp_err_t Board::init()
{
    if (ready_) return ESP_OK;
    gpio_hold_dis(kHostedReset);
    gpio_hold_dis(kEthPhyReset);

    i2c_config_t config     = {};
    config.mode             = I2C_MODE_MASTER;
    config.sda_io_num       = kSystemI2cSda;
    config.scl_io_num       = kSystemI2cScl;
    config.sda_pullup_en    = true;
    config.scl_pullup_en    = true;
    config.master.clk_speed = 400000;
    legacyBus_              = i2c_bus_create(I2C_NUM_0, &config);
    if (legacyBus_ == nullptr) {
        health_ = "系统 I2C 创建失败";
        return ESP_FAIL;
    }
    systemBus_ = i2c_bus_get_internal_bus_handle(legacyBus_);
    if (systemBus_ == nullptr) {
        health_ = "系统 I2C 句柄不可用";
        return ESP_FAIL;
    }

    upgradeIfNeeded();

    if (ioe_.begin(legacyBus_, kIoeAddress, 400000, M5IOE1_INT_MODE_POLLING) != M5IOE1_OK) {
        health_ = "M5IOE1 初始化失败";
        ESP_LOGE(TAG, "%s", health_.c_str());
        return ESP_ERR_NOT_FOUND;
    }
    ioe_.getVersion(&ioeVersion_);
    if (pmic_.begin(legacyBus_, kPmicAddress, M5PM1_I2C_FREQ_400K) != M5PM1_OK) {
        health_ = "M5PM1 初始化失败";
        ESP_LOGE(TAG, "%s", health_.c_str());
        return ESP_ERR_NOT_FOUND;
    }
    pmic_.getHwVersion(&pmicHw_);
    pmic_.getSwVersion(&pmicFw_);

    for (uint8_t port = 0; port < 16; ++port) {
        const esp_err_t err = setGrovePower(port, false);
        if (err != ESP_OK) ESP_LOGW(TAG, "port %u power-off failed", port);
    }
    ready_ = true;
    setStatusLed(0, 0, 32);
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "IOE 0x%02X PM1 hw 0x%02X fw 0x%02X", ioeVersion_, pmicHw_, pmicFw_);
    health_ = buffer;
    ESP_LOGI(TAG, "%s", health_.c_str());
    return ESP_OK;
}

void Board::upgradeIfNeeded()
{
    uint8_t ioeVersion = 0;
    M5IOE1 probe;
    const bool ioePresent = probe.begin(legacyBus_, kIoeAddress, 100000, M5IOE1_INT_MODE_POLLING) == M5IOE1_OK &&
                            probe.getVersion(&ioeVersion) == M5IOE1_OK;
    if (ioePresent && ioeVersion != kIoeTargetVersion) {
        ESP_LOGW(TAG, "M5IOE1 firmware 0x%02X, upgrading to 0x%02X", ioeVersion, kIoeTargetVersion);
        IOExpanderIAP iap(legacyBus_);
        iap.setAppAddresses(kIoeAddress, kIoeAddress);
        const IOExpanderIAP::Result result = iap.update(ioExpanderIAPFirmwareDefault);
        ESP_LOGW(TAG, "M5IOE1 upgrade %s", result.success ? "ok" : IOExpanderIAP::errorToString(result.error));
    }

    uint8_t hw = 0;
    uint8_t fw = 0;
    M5PM1 pmic;
    const bool pmicPresent = pmic.begin(legacyBus_, kPmicAddress, M5PM1_I2C_FREQ_100K) == M5PM1_OK &&
                             pmic.getHwVersion(&hw) == M5PM1_OK && pmic.getSwVersion(&fw) == M5PM1_OK;
    if (pmicPresent && hw == kPmicTargetHw && fw != kPmicTargetFw) {
        ESP_LOGW(TAG, "M5PM1 firmware 0x%02X, upgrading to 0x%02X", fw, kPmicTargetFw);
        PMICExpanderIAP iap(legacyBus_);
        iap.setAppAddresses(kPmicAddress, kPmicAddress);
        const PMICExpanderIAP::Result result = iap.update(pmicExpanderIAPFirmwareDefault);
        ESP_LOGW(TAG, "M5PM1 upgrade %s", result.success ? "ok" : PMICExpanderIAP::errorToString(result.error));
    } else if (pmicPresent && hw != kPmicTargetHw) {
        ESP_LOGW(TAG, "M5PM1 hardware 0x%02X is not HW5; firmware upgrade skipped", hw);
    }
}

esp_err_t Board::setGrovePower(uint8_t port, bool enabled)
{
    if (port >= 16) return ESP_ERR_INVALID_ARG;
    const GrovePin& pin = kGrovePins[port];
    if (pin.chargeEnable) {
        return pmic_.setChargeEnable(enabled) == M5PM1_OK ? ESP_OK : ESP_FAIL;
    }
    if (pin.enablePin < 0) return ESP_ERR_NOT_SUPPORTED;
    if (pin.enableOnPmic) {
        pmic_.pinMode(static_cast<m5pm1_gpio_num_t>(pin.enablePin), OUTPUT);
        pmic_.digitalWrite(static_cast<m5pm1_gpio_num_t>(pin.enablePin), enabled ? 1 : 0);
    } else {
        ioe_.pinMode(static_cast<m5ioe1_pin_t>(pin.enablePin), OUTPUT);
        ioe_.digitalWrite(static_cast<m5ioe1_pin_t>(pin.enablePin), enabled ? 1 : 0);
    }
    return ESP_OK;
}

bool Board::grovePower(uint8_t port)
{
    if (port >= 16) return false;
    const GrovePin& pin = kGrovePins[port];
    if (pin.chargeEnable) {
        uint8_t config = 0;
        return pmic_.getPowerConfig(&config) == M5PM1_OK && (config & M5PM1_PWR_CFG_CHG_EN) != 0;
    }
    if (pin.enablePin < 0) return false;
    if (pin.enableOnPmic) return pmic_.digitalRead(static_cast<m5pm1_gpio_num_t>(pin.enablePin)) > 0;
    return ioe_.digitalRead(static_cast<m5ioe1_pin_t>(pin.enablePin)) > 0;
}

esp_err_t Board::setUsbPower(bool enabled)
{
    pmic_.pinMode(M5PM1_GPIO_NUM_1, OUTPUT);
    pmic_.digitalWrite(M5PM1_GPIO_NUM_1, enabled ? 1 : 0);
    usbPower_ = enabled;
    ESP_LOGI(TAG, "USB-A 5V VBUS %s", enabled ? "ON" : "OFF");
    return ESP_OK;
}

esp_err_t Board::setStatusLed(uint8_t red, uint8_t green, uint8_t blue)
{
    ledR_ = red;
    ledG_ = green;
    ledB_ = blue;
    // Schematic: RED = PM1 LED_EN (active-high), GREEN = PM1_G4 (active-low), BLUE = PM1_G0 (active-low).
    pmic_.setLedEnLevel(red > 0);
    pmic_.pinMode(M5PM1_GPIO_NUM_4, OUTPUT);
    pmic_.pinMode(M5PM1_GPIO_NUM_0, OUTPUT);
    pmic_.digitalWrite(M5PM1_GPIO_NUM_4, green > 0 ? 0 : 1);
    pmic_.digitalWrite(M5PM1_GPIO_NUM_0, blue > 0 ? 0 : 1);
    return ESP_OK;
}

esp_err_t Board::setManualLed(uint8_t red, uint8_t green, uint8_t blue)
{
    ledAuto_ = false;
    return setStatusLed(red, green, blue);
}

void Board::setAutoLed()
{
    ledAuto_ = true;
}

}  // namespace hub
