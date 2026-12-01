#pragma once

#include "io_expander_iap.h"
#include "app_without_flash.h"

static const IOExpanderIAP::Firmware ioExpanderIAPFirmwareDefault = {
    "M5IOE1 SW W 6MHz 0x4F-0x50",
    'W',
    0x08001000UL,
    ioeW6MHzHexData,
    ioeW6MHzHexLength,
};

static const IOExpanderIAP::Firmware *const ioExpanderIAPFirmwares[] = {
    &ioExpanderIAPFirmwareDefault,
};

static const uint8_t ioExpanderIAPFirmwareCount =
    sizeof(ioExpanderIAPFirmwares) / sizeof(ioExpanderIAPFirmwares[0]);
