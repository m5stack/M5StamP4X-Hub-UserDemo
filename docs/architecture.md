# StamP4X Hub Factory Firmware Architecture

**English** | [中文](architecture.zh-CN.md)

The firmware project is in `hub-firmware/`. The web console is in `hub-web/` and is embedded into the firmware Flash at build time.

## Runtime path

One image supports Ethernet and ESP-Hosted. At boot, the IP101GRI Ethernet interface starts first. Wireless probing runs in a separate task: when a C6 or C5 is present on SDIO, the Hub starts `M5-P4X-Hub-XXXX` at the fixed address `192.168.4.1` and uses a built-in DNS responder to answer AP client queries so a phone opens the local page. If probing fails, the reason is logged and Ethernet continues to work. If DHCP times out, the Hub falls back to `169.254.x.x` for direct cable connections to a PC.

C5 and C6 share one host image. The build-time expected slave is C6. The `esp_hosted` check that asserts when the slave chip differs is changed to log a warning and continue, so a C5 does not crash the host. Whether the C5 RPC is fully compatible with this host version still needs hardware verification.

## Layers

HTTP and WebSocket both call the same `invokeApi`. Port configuration first passes through `planResources`: up to 5 UART/Chain ports, 8 PWM/servo channels, 4 distinct PWM frequencies, and 1 additional hardware I2C port. Other I2C ports use software I2C. RGB shares a pool of 4 RMT TX channels; additional strips share channels and use `rmt_disable`, `rmt_tx_switch_gpio` and `rmt_enable` before changing GPIO. PORT.13 can only be I2C because it shares the system I2C bus with M5PM1, M5IOE1 and INA226.

Configuration is stored in NVS with schema 1. Importing a configuration runs resource planning first and rejects resource conflicts. The network control plane provides only HTTP REST and WebSocket.

## Polling

One fast task, `port_fast`, polls GPIO, ADC, PWM and servo ports every 50 ms. GPIO inputs configure both-edge interrupts; an edge interrupt notifies the fast task, which immediately scans the fast ports again.

Each port has a separate slow task, `port_slow_00` through `port_slow_15`. Each slow task checks its scheduling time every 100 ms and polls Chain, I2C, UART and RGB ports. The normal interval is 500 ms and is controlled by the port's `auto_read` setting. After 3 consecutive failures, the next slow poll backs off to 2 seconds; a success restores the 500 ms interval.

Port state is marked dirty only when metrics change. WebSocket publishing is coalesced to at most once every 100 ms; device actions and GPIO edges can force a publish. The complete JSON is compared before publishing, so unchanged state is not broadcast.

## Drivers

GPIO, ADC, PWM, servo, raw I2C, UART, WS2812/SK6812 and M5 Chain are built-in drivers. I2C Units are implemented from upstream register definitions instead of linking all of M5UnitUnified into the image. M5UnitUnified supports native ESP-IDF and `i2c_master_bus_handle_t`, but its sub-libraries bring in M5HAL/M5Utility and can conflict with the system I2C bus already used by PM1, IOE1 and INA226. ENV, 8Angle, 8Encoder, 4Relay, PaHub, ADC, RTC and similar devices are therefore implemented directly from the official register tables, with device ids matching the upstream libraries. Models without a dedicated driver are not marked as having one in the catalog.

The Chain frame format matches [m5stack/M5Chain](https://github.com/m5stack/M5Chain): `AA 55 | length | index | cmd | data | crc | 55 AA`, 115200 8N1. Type codes come from `ChainCommon.hpp`.
