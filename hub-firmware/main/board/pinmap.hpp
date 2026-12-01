#pragma once

#include "driver/gpio.h"
#include "M5IOE1.h"
#include "M5PM1.h"

namespace hub {

struct GrovePin {
    int8_t enablePin;
    bool enableOnPmic;
    bool chargeEnable;
    gpio_num_t a;
    gpio_num_t b;
    bool adcCapable;
};

constexpr GrovePin kGrovePins[16] = {
    {M5IOE1_PIN_6, false, false, GPIO_NUM_20, GPIO_NUM_12, true},
    {M5IOE1_PIN_7, false, false, GPIO_NUM_23, GPIO_NUM_15, true},
    {M5IOE1_PIN_14, false, false, GPIO_NUM_16, GPIO_NUM_8, true},
    {M5IOE1_PIN_1, false, false, GPIO_NUM_49, GPIO_NUM_6, true},
    {M5IOE1_PIN_5, false, false, GPIO_NUM_17, GPIO_NUM_9, true},
    {M5IOE1_PIN_10, false, false, GPIO_NUM_22, GPIO_NUM_14, true},
    {M5IOE1_PIN_12, false, false, GPIO_NUM_50, GPIO_NUM_7, true},
    {M5IOE1_PIN_11, false, false, GPIO_NUM_21, GPIO_NUM_13, true},
    {M5IOE1_PIN_4, false, false, GPIO_NUM_19, GPIO_NUM_11, true},
    {M5IOE1_PIN_13, false, false, GPIO_NUM_18, GPIO_NUM_10, true},
    {M5IOE1_PIN_9, false, false, GPIO_NUM_4, GPIO_NUM_5, false},
    {M5IOE1_PIN_2, false, false, GPIO_NUM_34, GPIO_NUM_39, false},
    {-1, false, true, GPIO_NUM_37, GPIO_NUM_38, false},
    {M5IOE1_PIN_3, false, false, GPIO_NUM_0, GPIO_NUM_1, false},
    {M5IOE1_PIN_8, false, false, GPIO_NUM_26, GPIO_NUM_27, false},
    {M5PM1_GPIO_NUM_2, true, false, GPIO_NUM_3, GPIO_NUM_2, false},
};

constexpr gpio_num_t kSystemI2cSda = GPIO_NUM_0;
constexpr gpio_num_t kSystemI2cScl = GPIO_NUM_1;
constexpr int kEthPhyAddr          = 1;
constexpr gpio_num_t kEthPhyReset  = GPIO_NUM_52;
constexpr gpio_num_t kEthMdc       = GPIO_NUM_31;
constexpr gpio_num_t kEthMdio      = GPIO_NUM_36;
constexpr gpio_num_t kEthClock     = GPIO_NUM_32;
constexpr gpio_num_t kEthTxEn      = GPIO_NUM_33;
constexpr gpio_num_t kEthTxd0      = GPIO_NUM_41;
constexpr gpio_num_t kEthTxd1      = GPIO_NUM_35;
constexpr gpio_num_t kEthRxdv      = GPIO_NUM_28;
constexpr gpio_num_t kEthRxd0      = GPIO_NUM_29;
constexpr gpio_num_t kEthRxd1      = GPIO_NUM_30;
constexpr gpio_num_t kHostedReset  = GPIO_NUM_42;

constexpr uint8_t kIoeAddress       = 0x4F;
constexpr uint8_t kPmicAddress      = 0x6E;
constexpr uint8_t kInaAddress       = 0x40;
constexpr uint8_t kIoeTargetVersion = 'W';
constexpr uint8_t kPmicTargetHw     = 0x05;
constexpr uint8_t kPmicTargetFw     = 'T';

}  // namespace hub
