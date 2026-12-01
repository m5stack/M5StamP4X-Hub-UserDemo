# StamP4X Hub Firmware

**English** | [中文](README.zh-CN.md)

ESP-IDF 6.1, target `esp32p4`. One image covers Ethernet and, when a C6/C5 add-on is detected at boot, Wi-Fi through ESP-Hosted.

```bash
cd hub-web && npm install && npm run build
cd ../hub-firmware
source ~/esp/master/esp-idf/export.sh
python3 tools/pack_web.py      # embeds hub-web/dist into main/web/web_assets_gen.cpp
idf.py build
idf.py -p /dev/ttyACM0 flash
```

## Layout

| Path | Contents |
| --- | --- |
| `main/board/` | Board bring-up: M5PM1 power, M5IOE1 IO expander, system I2C, pin map |
| `main/core/` | Port engine (per-port tasks, resource plan), REST/RPC API, config store, event bus |
| `main/devices/` | Port drivers: GPIO, ADC, PWM/servo, RGB (RMT pool), I2C units, M5 Chain, UART |
| `main/net/` | Ethernet, ESP-Hosted Wi-Fi AP/STA, mDNS, UDP discovery, captive DNS |
| `main/system/` | Auth, power telemetry, USB-A storage and offline OTA |
| `main/web/` | HTTP server, WebSocket, embedded web assets |
| `portable/` | Hardware-independent code with host unit tests |
| `components/` | M5PM1, M5IOE1, INA226 and IP101 PHY drivers, expander IAP images |

`CMakeLists.txt` patches the ESP-Hosted host driver so that a C5 slave doesn't trip the "slave chip differs from build target" assert.

## ESP-Iris debugging

The firmware includes `espressif/esp_iris`. To view logs, state and memory in a browser:

```bash
python3 managed_components/espressif__esp_iris/esp_iris.py web --usb-serial-jtag /dev/ttyACM0 --port 8444
```

Open `http://127.0.0.1:8444/`. The gateway holds the serial port; stop it before flashing or running `idf.py monitor`.

Protocol, architecture and device list are in [`../docs/`](../docs/).
