#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(ARDUINO)
#include <Arduino.h>
#include <Wire.h>
#define IOEXPANDERIAP_BACKEND_ARDUINO 1
#elif defined(ESP_PLATFORM)
#include "driver/gpio.h"
#include "hal/i2c_types.h"
#define IOEXPANDERIAP_BACKEND_IDF 1
#ifndef _I2C_BUS_H_
typedef void *i2c_bus_handle_t;
#endif
#else
#error "IOExpanderIAP requires either Arduino or ESP-IDF."
#endif

#ifndef IOEXPANDERIAP_MAX_PAGE_SIZE
#define IOEXPANDERIAP_MAX_PAGE_SIZE 240
#endif

class IOExpanderIAP {
public:
  struct Firmware {
    const char *name;
    uint8_t softwareVersion;
    uint32_t applicationAddress;
    const uint8_t *data;
    uint32_t length;
  };

  enum Error : uint8_t {
    Ok = 0,
    NullFirmware,
    ZeroLength,
    InvalidPageSize,
    AppAddressNotSet,
    VersionReadFailed,
    ClockReadFailed,
    TriggerFailed,
    BootloaderTimeout,
    WriteFailed,
    JumpFailed
  };

  struct Config {
    uint8_t oldAppAddress = 0x00;
    uint8_t newAppAddress = 0x00;
    uint8_t bootloaderAddress = 0x5F;
    uint8_t versionRegister = 0x02;
    uint8_t clockRegister = 0xF0;
    uint8_t clock6MHzValue = 0x06;
    uint8_t triggerRegister = 0xFD;
    uint8_t triggerValue = 0x1A;
    uint32_t applicationAddress = 0x08001000UL;
    uint16_t pageSize = 128;
    uint32_t i2cClock = 100000UL;
    uint32_t enterTimeoutMs = 10000UL;
    uint32_t readyTimeoutMs = 10000UL;
    uint32_t exitTimeoutMs = 10000UL;
    uint16_t pollIntervalMs = 100;
    uint16_t postTriggerDelayMs = 100;
    uint16_t postUpgradeDelayMs = 300;
    uint16_t pageDelayMs = 50;
    uint16_t txBufferSize = 1000;
  };

  struct ClockInfo {
    uint8_t address = 0;
    uint8_t registerValue = 0;
    uint8_t clockMHz = 0;
  };

  struct Result {
    bool success = false;
    Error error = Ok;
    uint8_t oldSoftwareVersion = 0;
    uint8_t newSoftwareVersion = 0;
    uint32_t bytesWritten = 0;
    uint32_t totalBytes = 0;
  };

  typedef void (*StatusCallback)(const char *message, void *userData);
  typedef void (*ProgressCallback)(uint32_t bytesWritten, uint32_t totalBytes,
                                   float percent, void *userData);

#if IOEXPANDERIAP_BACKEND_ARDUINO
  explicit IOExpanderIAP(TwoWire &wire = Wire);
#elif IOEXPANDERIAP_BACKEND_IDF
  explicit IOExpanderIAP(i2c_bus_handle_t bus = nullptr);
#endif
  ~IOExpanderIAP();

  void begin(uint32_t i2cClock = 100000UL);
#if IOEXPANDERIAP_BACKEND_ARDUINO
  void setWire(TwoWire &wire);
#elif IOEXPANDERIAP_BACKEND_IDF
  bool begin(i2c_port_t port, gpio_num_t sdaPin, gpio_num_t sclPin,
             uint32_t i2cClock = 100000UL, bool enablePullups = true);
  void setBus(i2c_bus_handle_t bus);
  i2c_bus_handle_t bus() const;
#endif
  void setAppAddress(uint8_t appAddress);
  void setAppAddresses(uint8_t oldAppAddress, uint8_t newAppAddress);
  void setConfig(const Config &config);
  Config &config();
  const Config &config() const;

#if IOEXPANDERIAP_BACKEND_ARDUINO
  void setLogStream(Stream *stream);
#endif
  void onStatus(StatusCallback callback, void *userData = nullptr);
  void onProgress(ProgressCallback callback, void *userData = nullptr);

  Error lastError() const;
  static const char *errorToString(Error error);

  bool readSoftwareVersion(uint8_t &version);
  bool readSystemClockInfo(ClockInfo &info);
  bool printSystemClock();
  bool triggerUpgradeMode();
  bool enterIAP();
  bool writeFirmware(const uint8_t *firmware, uint32_t firmwareSize);
  bool jumpToApplication();
  Result update(const uint8_t *firmware, uint32_t firmwareSize,
                bool readVersionAfter = true);
  Result update(const Firmware &firmware, bool readVersionAfter = true);

  uint8_t scan(uint8_t *addresses, uint8_t maxAddresses);
  bool isDevicePresent(uint8_t address);
  bool appAddressConfigured() const;

private:
  bool requireAppAddresses(bool readVersionAfter);
  bool readSoftwareVersion(uint8_t address, uint8_t &version);
  bool findReadableAppAddress(uint8_t &address);
  bool waitForAddress(uint8_t address, bool present, uint32_t timeoutMs);
  bool writeCommand(uint8_t address, uint8_t command);
  bool readRegister(uint8_t address, uint8_t reg, uint8_t *data, uint16_t len);
  bool writeRegister(uint8_t address, uint8_t reg, const uint8_t *data,
                     uint16_t len);
  bool writeBytes(uint8_t address, const uint8_t *data, uint16_t len);
  bool writeRegisterByte(uint8_t address, uint8_t reg, uint8_t value);
  bool setError(Error error);
  void clearError();
  void status(const char *message);
  void progress(uint32_t bytesWritten, uint32_t totalBytes);
  void applyClock();
  void ensureTxBuffer(size_t requiredSize);

#if IOEXPANDERIAP_BACKEND_ARDUINO
  TwoWire *_wire;
  Stream *_logStream;
#elif IOEXPANDERIAP_BACKEND_IDF
  i2c_bus_handle_t _bus;
  bool _ownsBus;
#endif
  Config _config;
  Error _lastError;
  StatusCallback _statusCallback;
  void *_statusUserData;
  ProgressCallback _progressCallback;
  void *_progressUserData;
};
