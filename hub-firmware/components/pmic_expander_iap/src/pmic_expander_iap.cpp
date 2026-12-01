#include "pmic_expander_iap.h"

#include <stdio.h>
#include <string.h>

#if PMICEXPANDERIAP_BACKEND_IDF
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c_bus.h"
#endif

namespace {
const uint8_t OPC_WREN  = 0x06;
const uint8_t OPC_USRCD = 0x77;
const uint16_t MIN_POST_UPGRADE_VERSION_DELAY_MS = 300;

uint32_t iapMillis()
{
#if PMICEXPANDERIAP_BACKEND_ARDUINO
    return millis();
#else
    return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
#endif
}

void iapDelay(uint32_t delayMs)
{
#if PMICEXPANDERIAP_BACKEND_ARDUINO
    delay(delayMs);
#else
    vTaskDelay(pdMS_TO_TICKS(delayMs));
#endif
}
}  // namespace

#if PMICEXPANDERIAP_BACKEND_ARDUINO
PMICExpanderIAP::PMICExpanderIAP(TwoWire &wire)
    : _wire(&wire),
      _logStream(nullptr),
      _lastError(Ok),
      _statusCallback(nullptr),
      _statusUserData(nullptr),
      _progressCallback(nullptr),
      _progressUserData(nullptr)
{
}
#elif PMICEXPANDERIAP_BACKEND_IDF
PMICExpanderIAP::PMICExpanderIAP(i2c_bus_handle_t bus)
    : _bus(bus),
      _ownsBus(false),
      _lastError(Ok),
      _statusCallback(nullptr),
      _statusUserData(nullptr),
      _progressCallback(nullptr),
      _progressUserData(nullptr)
{
}
#endif

PMICExpanderIAP::~PMICExpanderIAP()
{
#if PMICEXPANDERIAP_BACKEND_IDF
    if (_ownsBus && _bus != nullptr) {
        i2c_bus_delete(&_bus);
        _ownsBus = false;
    }
#endif
}

void PMICExpanderIAP::begin(uint32_t i2cClock)
{
    _config.i2cClock = i2cClock;
    applyClock();
}

#if PMICEXPANDERIAP_BACKEND_ARDUINO
void PMICExpanderIAP::setWire(TwoWire &wire)
{
    _wire = &wire;
}
#elif PMICEXPANDERIAP_BACKEND_IDF
bool PMICExpanderIAP::begin(i2c_port_t port, gpio_num_t sdaPin, gpio_num_t sclPin,
                          uint32_t i2cClock, bool enablePullups)
{
    _config.i2cClock = i2cClock;

    if (_ownsBus && _bus != nullptr) {
        i2c_bus_delete(&_bus);
        _ownsBus = false;
    }

    i2c_config_t config = {};
    config.mode         = I2C_MODE_MASTER;
    config.sda_io_num   = sdaPin;
    config.scl_io_num   = sclPin;
    config.sda_pullup_en = enablePullups;
    config.scl_pullup_en = enablePullups;
    config.master.clk_speed = i2cClock;

    _bus     = i2c_bus_create(port, &config);
    _ownsBus = _bus != nullptr;
    return _bus != nullptr;
}

void PMICExpanderIAP::setBus(i2c_bus_handle_t bus)
{
    if (_ownsBus && _bus != nullptr) {
        i2c_bus_delete(&_bus);
    }
    _bus     = bus;
    _ownsBus = false;
}

i2c_bus_handle_t PMICExpanderIAP::bus() const
{
    return _bus;
}
#endif

void PMICExpanderIAP::setAppAddress(uint8_t appAddress)
{
    setAppAddresses(appAddress, appAddress);
}

void PMICExpanderIAP::setAppAddresses(uint8_t oldAppAddress, uint8_t newAppAddress)
{
    _config.oldAppAddress = oldAppAddress;
    _config.newAppAddress = newAppAddress;
}

void PMICExpanderIAP::setConfig(const Config &config)
{
    _config = config;
}

PMICExpanderIAP::Config &PMICExpanderIAP::config()
{
    return _config;
}

const PMICExpanderIAP::Config &PMICExpanderIAP::config() const
{
    return _config;
}

#if PMICEXPANDERIAP_BACKEND_ARDUINO
void PMICExpanderIAP::setLogStream(Stream *stream)
{
    _logStream = stream;
}
#endif

void PMICExpanderIAP::onStatus(StatusCallback callback, void *userData)
{
    _statusCallback = callback;
    _statusUserData = userData;
}

void PMICExpanderIAP::onProgress(ProgressCallback callback, void *userData)
{
    _progressCallback = callback;
    _progressUserData = userData;
}

PMICExpanderIAP::Error PMICExpanderIAP::lastError() const
{
    return _lastError;
}

const char *PMICExpanderIAP::errorToString(Error error)
{
    switch (error) {
        case Ok:
            return "Ok";
        case NullFirmware:
            return "Firmware pointer is null";
        case ZeroLength:
            return "Firmware length is zero";
        case InvalidPageSize:
            return "Invalid page size";
        case AppAddressNotSet:
            return "Old or new application I2C address is not set";
        case VersionReadFailed:
            return "Failed to read software version";
        case TriggerFailed:
            return "Failed to trigger upgrade mode";
        case BootloaderTimeout:
            return "Bootloader timeout";
        case WriteFailed:
            return "Firmware write failed";
        case JumpFailed:
            return "Failed to jump to application";
        default:
            return "Unknown error";
    }
}

bool PMICExpanderIAP::readSoftwareVersion(uint8_t &version)
{
    clearError();
    if (!requireAppAddresses(false)) {
        return false;
    }

    return readSoftwareVersion(_config.oldAppAddress, version);
}

bool PMICExpanderIAP::triggerUpgradeMode()
{
    clearError();
    if (!requireAppAddresses(false)) {
        return false;
    }

    status("Triggering upgrade mode");
    if (!writeRegisterByte(_config.oldAppAddress, _config.triggerRegister, _config.triggerValue)) {
        return setError(TriggerFailed);
    }

    iapDelay(_config.postTriggerDelayMs);
    return true;
}

bool PMICExpanderIAP::enterIAP()
{
    clearError();
    status("Waiting for bootloader");
    if (!waitForAddress(_config.bootloaderAddress, true, _config.enterTimeoutMs)) {
        return setError(BootloaderTimeout);
    }

    status("Sending write-enable command");
    if (!writeCommand(_config.bootloaderAddress, OPC_WREN)) {
        return setError(BootloaderTimeout);
    }

    status("Bootloader is ready");
    return true;
}

bool PMICExpanderIAP::writeFirmware(const uint8_t *firmware, uint32_t firmwareSize)
{
    clearError();
    if (firmware == nullptr) {
        return setError(NullFirmware);
    }
    if (firmwareSize == 0) {
        return setError(ZeroLength);
    }
    if (_config.pageSize == 0 || _config.pageSize > PMICEXPANDERIAP_MAX_PAGE_SIZE) {
        return setError(InvalidPageSize);
    }

    status("Writing firmware");

    const size_t packetOverhead                     = 8;
    uint8_t packet[PMICEXPANDERIAP_MAX_PAGE_SIZE + 8] = {0};
    uint32_t bytesWritten                           = 0;
    uint32_t address                                = _config.applicationAddress;

    ensureTxBuffer(_config.pageSize + packetOverhead);

    while (bytesWritten < firmwareSize) {
        const uint32_t bytesLeft = firmwareSize - bytesWritten;
        const uint16_t dataLen   = bytesLeft > _config.pageSize ? _config.pageSize : bytesLeft;

        packet[0] = OPC_WREN;
        packet[1] = static_cast<uint8_t>(address >> 24);
        packet[2] = static_cast<uint8_t>(address >> 16);
        packet[3] = static_cast<uint8_t>(address >> 8);
        packet[4] = static_cast<uint8_t>(address);
        packet[5] = 0;
        packet[6] = static_cast<uint8_t>(dataLen);
        packet[7] = 0xFF;

        memcpy(&packet[packetOverhead], &firmware[bytesWritten], dataLen);

        if (!waitForAddress(_config.bootloaderAddress, true, _config.readyTimeoutMs)) {
            return setError(BootloaderTimeout);
        }

        if (!writeBytes(_config.bootloaderAddress, packet, dataLen + packetOverhead)) {
            return setError(WriteFailed);
        }

        bytesWritten += dataLen;
        address += dataLen;
        progress(bytesWritten, firmwareSize);
        iapDelay(_config.pageDelayMs);
    }

    status("Firmware write complete");
    return true;
}

bool PMICExpanderIAP::jumpToApplication()
{
    clearError();
    status("Jumping to application");

    const uint32_t start = iapMillis();
    do {
        writeCommand(_config.bootloaderAddress, OPC_USRCD);
        iapDelay(_config.pollIntervalMs);

        if (!isDevicePresent(_config.bootloaderAddress)) {
            status("Application started");
            return true;
        }
    } while (iapMillis() - start < _config.exitTimeoutMs);

    return setError(JumpFailed);
}

PMICExpanderIAP::Result PMICExpanderIAP::update(const uint8_t *firmware, uint32_t firmwareSize, bool readVersionAfter)
{
    Result result;
    result.totalBytes = firmwareSize;
    char statusMessage[96] = {0};

    clearError();
    const bool bootloaderActive = isDevicePresent(_config.bootloaderAddress);

    if (bootloaderActive) {
        snprintf(statusMessage, sizeof(statusMessage),
                 "Detected bootloader at 0x%02X", _config.bootloaderAddress);
        status(statusMessage);
        status("Device is already in bootloader mode, skipping trigger and starting recovery upgrade");
        result.oldSoftwareVersion = '?';

        if (readVersionAfter && _config.newAppAddress == 0) {
            setError(AppAddressNotSet);
            result.error = _lastError;
            return result;
        }
    } else {
        snprintf(statusMessage, sizeof(statusMessage),
                 "Bootloader not detected at 0x%02X", _config.bootloaderAddress);
        status(statusMessage);
        status("Running normal application upgrade flow");

        if (!requireAppAddresses(readVersionAfter)) {
            result.error = _lastError;
            return result;
        }

        if (!readSoftwareVersion(result.oldSoftwareVersion)) {
            result.error = _lastError;
            return result;
        }

        if (!triggerUpgradeMode()) {
            result.error = _lastError;
            return result;
        }
    }

    if (!enterIAP()) {
        result.error = _lastError;
        return result;
    }

    if (!writeFirmware(firmware, firmwareSize)) {
        result.error = _lastError;
        return result;
    }

    result.bytesWritten = firmwareSize;

    if (!jumpToApplication()) {
        result.error = _lastError;
        return result;
    }

    if (readVersionAfter) {
        const uint16_t delayMs = _config.postUpgradeDelayMs < MIN_POST_UPGRADE_VERSION_DELAY_MS
                                     ? MIN_POST_UPGRADE_VERSION_DELAY_MS
                                     : _config.postUpgradeDelayMs;
        iapDelay(delayMs);

        if (!readSoftwareVersion(_config.newAppAddress, result.newSoftwareVersion)) {
            result.error = _lastError;
            return result;
        }
    }

    result.success = true;
    result.error   = Ok;
    clearError();
    return result;
}

PMICExpanderIAP::Result PMICExpanderIAP::update(const Firmware &firmware, bool readVersionAfter)
{
    const uint32_t previousAddress = _config.applicationAddress;
    _config.applicationAddress     = firmware.applicationAddress;
    Result result                  = update(firmware.data, firmware.length, readVersionAfter);
    _config.applicationAddress     = previousAddress;
    return result;
}

uint8_t PMICExpanderIAP::scan(uint8_t *addresses, uint8_t maxAddresses)
{
#if PMICEXPANDERIAP_BACKEND_ARDUINO
    uint8_t count = 0;
    applyClock();

    for (uint8_t address = 1; address < 127; address++) {
        _wire->beginTransmission(address);
        if (_wire->endTransmission(true) == 0) {
            if (addresses != nullptr && count < maxAddresses) {
                addresses[count] = address;
            }
            count++;
        }
    }

    return count;
#else
    if (_bus == nullptr) {
        return 0;
    }
    return i2c_bus_scan(_bus, addresses, maxAddresses);
#endif
}

bool PMICExpanderIAP::isDevicePresent(uint8_t address)
{
#if PMICEXPANDERIAP_BACKEND_ARDUINO
    applyClock();
    _wire->beginTransmission(address);
    return _wire->endTransmission(true) == 0;
#else
    if (_bus == nullptr) {
        return false;
    }

    uint8_t addresses[127] = {0};
    const uint8_t found = i2c_bus_scan(_bus, addresses, sizeof(addresses));
    for (uint8_t i = 0; i < found; i++) {
        if (addresses[i] == address) {
            return true;
        }
    }
    return false;
#endif
}

bool PMICExpanderIAP::appAddressConfigured() const
{
    return _config.oldAppAddress != 0 && _config.newAppAddress != 0;
}

bool PMICExpanderIAP::requireAppAddresses(bool readVersionAfter)
{
    if (_config.oldAppAddress == 0 || (readVersionAfter && _config.newAppAddress == 0)) {
        return setError(AppAddressNotSet);
    }

    return true;
}

bool PMICExpanderIAP::readSoftwareVersion(uint8_t address, uint8_t &version)
{
    if (!readRegister(address, _config.versionRegister, &version, 1)) {
        return setError(VersionReadFailed);
    }

    return true;
}

bool PMICExpanderIAP::waitForAddress(uint8_t address, bool present, uint32_t timeoutMs)
{
    const uint32_t start = iapMillis();
    do {
        if (isDevicePresent(address) == present) {
            return true;
        }
        iapDelay(_config.pollIntervalMs);
    } while (iapMillis() - start < timeoutMs);

    return false;
}

bool PMICExpanderIAP::writeCommand(uint8_t address, uint8_t command)
{
    return writeBytes(address, &command, 1);
}

bool PMICExpanderIAP::readRegister(uint8_t address, uint8_t reg, uint8_t *data, uint16_t len)
{
    if (data == nullptr || len == 0) {
        return false;
    }

#if PMICEXPANDERIAP_BACKEND_ARDUINO
    applyClock();
    _wire->beginTransmission(address);
    if (_wire->write(reg) != 1) {
        _wire->endTransmission(true);
        return false;
    }
    if (_wire->endTransmission(false) != 0) {
        return false;
    }

    if (len > 255) {
        return false;
    }

    const uint8_t requested = _wire->requestFrom(address, static_cast<uint8_t>(len));
    if (requested != len) {
        return false;
    }

    for (uint16_t i = 0; i < len; i++) {
        if (!_wire->available()) {
            return false;
        }
        data[i] = _wire->read();
    }

    return true;
#else
    if (_bus == nullptr) {
        return false;
    }

    i2c_bus_device_handle_t device = i2c_bus_device_create(_bus, address, _config.i2cClock);
    if (device == nullptr) {
        return false;
    }

    const bool ok = i2c_bus_read_bytes(device, reg, len, data) == ESP_OK;
    i2c_bus_device_delete(&device);
    return ok;
#endif
}

bool PMICExpanderIAP::writeRegister(uint8_t address, uint8_t reg, const uint8_t *data, uint16_t len)
{
    if (data == nullptr && len > 0) {
        return false;
    }

#if PMICEXPANDERIAP_BACKEND_ARDUINO
    applyClock();
    _wire->beginTransmission(address);
    if (_wire->write(reg) != 1) {
        _wire->endTransmission(true);
        return false;
    }

    for (uint16_t i = 0; i < len; i++) {
        if (_wire->write(data[i]) != 1) {
            _wire->endTransmission(true);
            return false;
        }
    }

    return _wire->endTransmission(true) == 0;
#else
    if (_bus == nullptr) {
        return false;
    }

    i2c_bus_device_handle_t device = i2c_bus_device_create(_bus, address, _config.i2cClock);
    if (device == nullptr) {
        return false;
    }

    const uint8_t dummy = 0;
    const uint8_t *writeData = data != nullptr ? data : &dummy;
    const bool ok = i2c_bus_write_bytes(device, reg, len, writeData) == ESP_OK;
    i2c_bus_device_delete(&device);
    return ok;
#endif
}

bool PMICExpanderIAP::writeBytes(uint8_t address, const uint8_t *data, uint16_t len)
{
    if (data == nullptr || len == 0) {
        return false;
    }

#if PMICEXPANDERIAP_BACKEND_ARDUINO
    applyClock();
    _wire->beginTransmission(address);
    for (uint16_t i = 0; i < len; i++) {
        if (_wire->write(data[i]) != 1) {
            _wire->endTransmission(true);
            return false;
        }
    }

    return _wire->endTransmission(true) == 0;
#else
    if (_bus == nullptr) {
        return false;
    }

    i2c_bus_device_handle_t device = i2c_bus_device_create(_bus, address, _config.i2cClock);
    if (device == nullptr) {
        return false;
    }

    const bool ok = i2c_bus_write_bytes(device, NULL_I2C_MEM_ADDR, len, data) == ESP_OK;
    i2c_bus_device_delete(&device);
    return ok;
#endif
}

bool PMICExpanderIAP::writeRegisterByte(uint8_t address, uint8_t reg, uint8_t value)
{
    return writeRegister(address, reg, &value, 1);
}

bool PMICExpanderIAP::setError(Error error)
{
    _lastError = error;

#if PMICEXPANDERIAP_BACKEND_ARDUINO
    if (_logStream != nullptr) {
        _logStream->print("PMICExpanderIAP error: ");
        _logStream->println(errorToString(error));
    }
#endif

    return false;
}

void PMICExpanderIAP::clearError()
{
    _lastError = Ok;
}

void PMICExpanderIAP::status(const char *message)
{
#if PMICEXPANDERIAP_BACKEND_ARDUINO
    if (_logStream != nullptr) {
        _logStream->println(message);
    }
#endif

    if (_statusCallback != nullptr) {
        _statusCallback(message, _statusUserData);
    }
}

void PMICExpanderIAP::progress(uint32_t bytesWritten, uint32_t totalBytes)
{
    const float percent = totalBytes == 0 ? 0.0f : (bytesWritten * 100.0f) / totalBytes;

#if PMICEXPANDERIAP_BACKEND_ARDUINO
    if (_logStream != nullptr) {
        _logStream->print("Progress: ");
        _logStream->print(percent, 2);
        _logStream->println("%");
    }
#endif

    if (_progressCallback != nullptr) {
        _progressCallback(bytesWritten, totalBytes, percent, _progressUserData);
    }
}

void PMICExpanderIAP::applyClock()
{
#if PMICEXPANDERIAP_BACKEND_ARDUINO
    if (_wire != nullptr) {
        _wire->setClock(_config.i2cClock);
    }
#endif
}

void PMICExpanderIAP::ensureTxBuffer(size_t requiredSize)
{
#if defined(ARDUINO_ARCH_ESP32)
    if (_config.txBufferSize > 0 && _config.txBufferSize >= requiredSize) {
        _wire->setBufferSize(_config.txBufferSize);
    }
#else
    (void)requiredSize;
#endif
}
