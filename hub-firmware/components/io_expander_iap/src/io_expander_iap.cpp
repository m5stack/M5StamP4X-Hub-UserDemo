#include "io_expander_iap.h"

#include <stdio.h>
#include <string.h>

#if IOEXPANDERIAP_BACKEND_IDF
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
#if IOEXPANDERIAP_BACKEND_ARDUINO
    return millis();
#else
    return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
#endif
}

void iapDelay(uint32_t delayMs)
{
#if IOEXPANDERIAP_BACKEND_ARDUINO
    delay(delayMs);
#else
    vTaskDelay(pdMS_TO_TICKS(delayMs));
#endif
}
}  // namespace

#if IOEXPANDERIAP_BACKEND_ARDUINO
IOExpanderIAP::IOExpanderIAP(TwoWire &wire)
    : _wire(&wire),
      _logStream(nullptr),
      _lastError(Ok),
      _statusCallback(nullptr),
      _statusUserData(nullptr),
      _progressCallback(nullptr),
      _progressUserData(nullptr)
{
}
#elif IOEXPANDERIAP_BACKEND_IDF
IOExpanderIAP::IOExpanderIAP(i2c_bus_handle_t bus)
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

IOExpanderIAP::~IOExpanderIAP()
{
#if IOEXPANDERIAP_BACKEND_IDF
    if (_ownsBus && _bus != nullptr) {
        i2c_bus_delete(&_bus);
        _ownsBus = false;
    }
#endif
}

void IOExpanderIAP::begin(uint32_t i2cClock)
{
    _config.i2cClock = i2cClock;
    applyClock();
}

#if IOEXPANDERIAP_BACKEND_ARDUINO
void IOExpanderIAP::setWire(TwoWire &wire)
{
    _wire = &wire;
}
#elif IOEXPANDERIAP_BACKEND_IDF
bool IOExpanderIAP::begin(i2c_port_t port, gpio_num_t sdaPin, gpio_num_t sclPin,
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

void IOExpanderIAP::setBus(i2c_bus_handle_t bus)
{
    if (_ownsBus && _bus != nullptr) {
        i2c_bus_delete(&_bus);
    }
    _bus     = bus;
    _ownsBus = false;
}

i2c_bus_handle_t IOExpanderIAP::bus() const
{
    return _bus;
}
#endif

void IOExpanderIAP::setAppAddress(uint8_t appAddress)
{
    setAppAddresses(appAddress, appAddress);
}

void IOExpanderIAP::setAppAddresses(uint8_t oldAppAddress, uint8_t newAppAddress)
{
    _config.oldAppAddress = oldAppAddress;
    _config.newAppAddress = newAppAddress;
}

void IOExpanderIAP::setConfig(const Config &config)
{
    _config = config;
}

IOExpanderIAP::Config &IOExpanderIAP::config()
{
    return _config;
}

const IOExpanderIAP::Config &IOExpanderIAP::config() const
{
    return _config;
}

#if IOEXPANDERIAP_BACKEND_ARDUINO
void IOExpanderIAP::setLogStream(Stream *stream)
{
    _logStream = stream;
}
#endif

void IOExpanderIAP::onStatus(StatusCallback callback, void *userData)
{
    _statusCallback = callback;
    _statusUserData = userData;
}

void IOExpanderIAP::onProgress(ProgressCallback callback, void *userData)
{
    _progressCallback = callback;
    _progressUserData = userData;
}

IOExpanderIAP::Error IOExpanderIAP::lastError() const
{
    return _lastError;
}

const char *IOExpanderIAP::errorToString(Error error)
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
        case ClockReadFailed:
            return "Failed to read system clock register";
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

bool IOExpanderIAP::readSoftwareVersion(uint8_t &version)
{
    clearError();
    if (!requireAppAddresses(false)) {
        return false;
    }

    return readSoftwareVersion(_config.oldAppAddress, version);
}

bool IOExpanderIAP::readSystemClockInfo(ClockInfo &info)
{
    clearError();

    uint8_t address = 0;
    if (!findReadableAppAddress(address)) {
        return setError(AppAddressNotSet);
    }

    uint8_t registerValue = 0;
    if (!readRegister(address, _config.clockRegister, &registerValue, 1)) {
        const uint8_t fallbackAddress =
            address == _config.newAppAddress ? _config.oldAppAddress : _config.newAppAddress;

        if (fallbackAddress == 0 || fallbackAddress == address ||
            !readRegister(fallbackAddress, _config.clockRegister, &registerValue, 1)) {
            return setError(ClockReadFailed);
        }

        address = fallbackAddress;
    }

    info.address       = address;
    info.registerValue = registerValue;
    info.clockMHz      = registerValue == _config.clock6MHzValue ? 6 : 3;
    return true;
}

bool IOExpanderIAP::printSystemClock()
{
    ClockInfo info;
    if (!readSystemClockInfo(info)) {
        return false;
    }

    if (info.clockMHz == 6) {
        status("Current system clock: 6MHZ");
    } else {
        status("Current system clock: 3MHZ");
    }

    return true;
}

bool IOExpanderIAP::triggerUpgradeMode()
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

bool IOExpanderIAP::enterIAP()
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

bool IOExpanderIAP::writeFirmware(const uint8_t *firmware, uint32_t firmwareSize)
{
    clearError();
    if (firmware == nullptr) {
        return setError(NullFirmware);
    }
    if (firmwareSize == 0) {
        return setError(ZeroLength);
    }
    if (_config.pageSize == 0 || _config.pageSize > IOEXPANDERIAP_MAX_PAGE_SIZE) {
        return setError(InvalidPageSize);
    }

    status("Writing firmware");

    const size_t packetOverhead                     = 8;
    uint8_t packet[IOEXPANDERIAP_MAX_PAGE_SIZE + 8] = {0};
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

bool IOExpanderIAP::jumpToApplication()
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

IOExpanderIAP::Result IOExpanderIAP::update(const uint8_t *firmware, uint32_t firmwareSize, bool readVersionAfter)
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

IOExpanderIAP::Result IOExpanderIAP::update(const Firmware &firmware, bool readVersionAfter)
{
    const uint32_t previousAddress = _config.applicationAddress;
    _config.applicationAddress     = firmware.applicationAddress;
    Result result                  = update(firmware.data, firmware.length, readVersionAfter);
    _config.applicationAddress     = previousAddress;
    return result;
}

uint8_t IOExpanderIAP::scan(uint8_t *addresses, uint8_t maxAddresses)
{
#if IOEXPANDERIAP_BACKEND_ARDUINO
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

bool IOExpanderIAP::isDevicePresent(uint8_t address)
{
#if IOEXPANDERIAP_BACKEND_ARDUINO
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

bool IOExpanderIAP::appAddressConfigured() const
{
    return _config.oldAppAddress != 0 && _config.newAppAddress != 0;
}

bool IOExpanderIAP::requireAppAddresses(bool readVersionAfter)
{
    if (_config.oldAppAddress == 0 || (readVersionAfter && _config.newAppAddress == 0)) {
        return setError(AppAddressNotSet);
    }

    return true;
}

bool IOExpanderIAP::readSoftwareVersion(uint8_t address, uint8_t &version)
{
    if (!readRegister(address, _config.versionRegister, &version, 1)) {
        return setError(VersionReadFailed);
    }

    return true;
}

bool IOExpanderIAP::findReadableAppAddress(uint8_t &address)
{
    if (_config.newAppAddress != 0 && isDevicePresent(_config.newAppAddress)) {
        address = _config.newAppAddress;
        return true;
    }

    if (_config.oldAppAddress != 0 && isDevicePresent(_config.oldAppAddress)) {
        address = _config.oldAppAddress;
        return true;
    }

    if (_config.newAppAddress != 0) {
        address = _config.newAppAddress;
        return true;
    }

    if (_config.oldAppAddress != 0) {
        address = _config.oldAppAddress;
        return true;
    }

    return false;
}

bool IOExpanderIAP::waitForAddress(uint8_t address, bool present, uint32_t timeoutMs)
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

bool IOExpanderIAP::writeCommand(uint8_t address, uint8_t command)
{
    return writeBytes(address, &command, 1);
}

bool IOExpanderIAP::readRegister(uint8_t address, uint8_t reg, uint8_t *data, uint16_t len)
{
    if (data == nullptr || len == 0) {
        return false;
    }

#if IOEXPANDERIAP_BACKEND_ARDUINO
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

bool IOExpanderIAP::writeRegister(uint8_t address, uint8_t reg, const uint8_t *data, uint16_t len)
{
    if (data == nullptr && len > 0) {
        return false;
    }

#if IOEXPANDERIAP_BACKEND_ARDUINO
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

bool IOExpanderIAP::writeBytes(uint8_t address, const uint8_t *data, uint16_t len)
{
    if (data == nullptr || len == 0) {
        return false;
    }

#if IOEXPANDERIAP_BACKEND_ARDUINO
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

bool IOExpanderIAP::writeRegisterByte(uint8_t address, uint8_t reg, uint8_t value)
{
    return writeRegister(address, reg, &value, 1);
}

bool IOExpanderIAP::setError(Error error)
{
    _lastError = error;

#if IOEXPANDERIAP_BACKEND_ARDUINO
    if (_logStream != nullptr) {
        _logStream->print("IOExpanderIAP error: ");
        _logStream->println(errorToString(error));
    }
#endif

    return false;
}

void IOExpanderIAP::clearError()
{
    _lastError = Ok;
}

void IOExpanderIAP::status(const char *message)
{
#if IOEXPANDERIAP_BACKEND_ARDUINO
    if (_logStream != nullptr) {
        _logStream->println(message);
    }
#endif

    if (_statusCallback != nullptr) {
        _statusCallback(message, _statusUserData);
    }
}

void IOExpanderIAP::progress(uint32_t bytesWritten, uint32_t totalBytes)
{
    const float percent = totalBytes == 0 ? 0.0f : (bytesWritten * 100.0f) / totalBytes;

#if IOEXPANDERIAP_BACKEND_ARDUINO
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

void IOExpanderIAP::applyClock()
{
#if IOEXPANDERIAP_BACKEND_ARDUINO
    if (_wire != nullptr) {
        _wire->setClock(_config.i2cClock);
    }
#endif
}

void IOExpanderIAP::ensureTxBuffer(size_t requiredSize)
{
#if defined(ARDUINO_ARCH_ESP32)
    if (_config.txBufferSize > 0 && _config.txBufferSize >= requiredSize) {
        _wire->setBufferSize(_config.txBufferSize);
    }
#else
    (void)requiredSize;
#endif
}
