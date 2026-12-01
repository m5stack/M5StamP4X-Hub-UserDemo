# Grove / Chain Device Support

**English** | [中文](devices.zh-CN.md)

`support` comes from the firmware device catalog at `GET /api/v1/devices/catalog`. Each I2C entry provides both `name` (product or function name) and a separate `chip` (chip/address hint). The legacy configuration ids `m5.unit.env2` and `m5.unit.sht30` resolve to `m5.unit.env3`.

| Level | Meaning |
| --- | --- |
| driver | Firmware has a dedicated read/write implementation |
| protocol | Generic custom protocol editor; no dedicated device driver |

## Implemented drivers

- Port protocols: digital input/output, ADC (PORT.0–9), PWM, servo, I2C scan and raw read/write, and UART passthrough.
- Digital input/output always configures and exposes both A/B pins. Output actions can use `pin:"a"` / `pin:"b"` to change one pin; omit `pin` to write both pins; `level_a` and `level_b` can be controlled independently.
- PWM: `{pin:"a"|"b", freq, duty}`. The A/B pin is selected by port settings; a frequency change reallocates the LEDC timer, while runtime updates only change duty. Servos are fixed at 50 Hz.
- RGB: WS2812/SK6812, GRB/RGB/RGBW/GRBW, 1–512 LEDs, solid, rainbow, breath, chase, blink, gradient and per-pixel modes. Brightness scales from 0 to 255; `rgbw` is R,G,B,W and `grbw` is G,R,B,W (W is currently 0).
- Each of the first 4 RGB ports gets its own RMT TX channel and 10 MHz WS2812 encoder. Additional strips share channels; before a shared transmission the firmware runs `rmt_disable` → `rmt_tx_switch_gpio` → `rmt_enable` and never changes GPIO outside the INIT state.
- Chain: enumeration, type and firmware version, plus reads and raw commands for Chain Encoder, Chain Angle, Chain Key, Chain Joystick, Chain ToF, Unit ChainBus, Chain Switch, Chain Pedal, Chain PIR, Chain MIC, Chain Buzzer, Unit 8Servos2, Chain Mono, Chain RGB, Chain ENV, Chain IMU and Chain DLight.
- I2C Units: Unit ENV III (SHT30 temperature/humidity), Unit ENV IV (SHT40), AHT20 temperature/humidity module, Unit BPS (BMP280), Unit ENV Pro (BME688), Unit 10DoF barometer (SPA06), Unit DLight (BH1750), Unit CO2 (SCD40), Unit TVOC (SGP30), Unit 8Angle, Unit 8Encoder, Unit 4Relay, Unit PaHub, Unit ADC (ADS1115) and Unit RTC (BM8563). The dropdown shows the Unit name with the chip and address as a subtitle.
- When an I2C device does not respond, `metrics.found` returns the most recently scanned addresses and `metrics.error` reports the expected address and the devices actually present on the bus. A scan runs at most once every 5 seconds.
- SPA06 uses SPA06-003/SPL06-compatible coefficient compensation, addresses 0x76/0x77 and ID register 0x0D, which should read 0x1x. It outputs `temperature_c` and `pressure_hpa`.
- ENV Pro uses BME688 forced mode (320 °C/150 ms), addresses 0x77/0x76, and outputs `temperature_c`, `humidity`, `pressure_hpa` and `gas_kohm` when gas data is valid and stable.

The common fields in Chain `metrics.devices[]` are `index`, `type`, `name`, `firmware`, `brightness`, `online` and `events`; non-display devices also have `color`. `events` are newest first and limited to 12, each shaped like:

```json
{"ts_ms":123456,"key":"single","value":0,"raw":0}
```

Event keys use only `single`, `double`, `long`, `open`, `closed`, `sound_high`, `sound_low`, `motion`, `motion_clear`, `pedal_on`, `pedal_off`, `lux_low`, `lux_high`, `restored`, `env`, `imu` and `unknown`. Value changes and issued commands do not generate events. The top-level `metrics.now_ms` and `ts_ms` use the same `esp_timer` millisecond clock.

Chain actions: `rgb`, `brightness`, `clear_events`, `command`, `reset` (Encoder 0x13), `direction` (Encoder SET 0x15 / Angle SET 0x32 / Switch SET 0x32), `buzzer` (manual mode, frequency, duty, on/off), `display` (types 13/14), `params` and `param`.

Upstream repositories for register and command references:

- https://github.com/m5stack/M5UnitUnified
- https://github.com/m5stack/M5Unit-ENV
- https://github.com/m5stack/M5Unit-8Angle
- https://github.com/m5stack/M5Unit-8Encoder
- https://github.com/m5stack/M5Unit-RELAY
- https://github.com/m5stack/M5Chain

M5UnitUnified builds under ESP-IDF 5.1+ and accepts `i2c_master_bus_handle_t`. This firmware does not link the full library because its sub-libraries also pull in M5HAL/M5Utility and can conflict with PM1, IOE1 and INA226, which already use the system I2C bus. The Units above are driven directly from those libraries' register definitions. When adding a simple Unit, prefer one register description over embedding another Arduino adapter layer.

## Presets

Button, Dual Button, PIR, Relay, Limit, Hall, Light, Angle, Earth, Buzzer, Fan, Vibrator, Laser. They need no dedicated chip driver and resolve to the corresponding GPIO, ADC or PWM mode when selected.

## Port limits

- PORT.12: G37/G38 are UART0; at boot the ROM prints logs on G37.
- PORT.13: I2C only; addresses `0x40`, `0x4F` and `0x6E` are reserved.
- PORT.14: G26/G27 are shared with USB D-/D+.
- PORT.15: G2/G3 are shared with FPC reset and touch interrupt.
- At most 5 UART or Chain ports, 8 PWM/servo channels, and 4 distinct PWM frequencies at once.
- RMT has 4 TX channels; above 4 RGB ports, additional strips share channels and refresh in sequence.
