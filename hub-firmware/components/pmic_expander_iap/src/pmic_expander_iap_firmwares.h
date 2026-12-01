#pragma once

#include "pmic_expander_iap.h"
#include "app_without_flash.h"

static const PMICExpanderIAP::Firmware pmicExpanderIAPFirmwareDefault = {
    "StampTimerPower2 HW5 SW T 20260710",
    'T',
    0x08001000UL,
    pmicHw5THexData,
    pmicHw5THexLength,
};

static const PMICExpanderIAP::Firmware *const pmicExpanderIAPFirmwares[] = {
    &pmicExpanderIAPFirmwareDefault,
};

static const uint8_t pmicExpanderIAPFirmwareCount =
    sizeof(pmicExpanderIAPFirmwares) / sizeof(pmicExpanderIAPFirmwares[0]);
