# M5StamP4X Hub User Demo

**English** | [中文](README.zh-CN.md)

Factory firmware and web console for the **M5StamP4X Hub (SKU C163)**, an ESP32-P4 board with 16 Grove ports, 10/100 Ethernet and an optional ESP32-C6/C5 Wi-Fi add-on.

The firmware serves a browser console from the board itself. You can configure every port, read sensors and drive outputs without installing anything.

| Folder | Contents |
| --- | --- |
| `hub-firmware/` | ESP-IDF 6.1 firmware for the ESP32-P4 |
| `hub-web/` | Preact + Vite web console, embedded into the firmware at build time |
| `hub-sniffer/` | Device finder page, published to GitHub Pages; can also run as a desktop app |
| `docs/` | Protocol, architecture, and supported devices |

## Features

- 16 Grove ports with per-port 5 V power switching and INA226 power telemetry.
- Port modes: digital in/out, PWM, servo, ADC, I2C, UART, RGB LED strip, M5 Chain.
- RGB strips: WS2812 / SK6812, GRB / RGB / GRBW / RGBW order, colour, brightness, speed and effects.
- M5 Chain: bus enumeration; readings, events and device settings for Encoder, Angle, Key, Joystick, ToF, Switch, Pedal, PIR, MIC, Buzzer, 8Servos2, Mono, RGB matrix, ENV, IMU and DLight.
- I2C Units: ENV III / IV / Pro, BPS, DLight, CO2, TVOC, 8Angle, 8Encoder, 4Relay, PaHub, ADC, RTC, plus a custom register protocol editor.
- Networking: Ethernet with DHCP (falls back to link-local `169.254.x.x`), Wi-Fi AP and Wi-Fi client through a C6/C5 add-on, mDNS, UDP discovery.
- Control from your own code: HTTP REST and WebSocket APIs, see [docs/protocol.md](docs/protocol.md).
- Firmware update over the network or from a USB drive.

## Getting started

### 1. Connect the Hub

Use either connection:

- **Ethernet:** plug the Hub into a router or switch. It gets an address by DHCP. A cable straight to a PC also works; the Hub then uses a `169.254.x.x` address.
- **Wi-Fi AP:** needs a C6 or C5 add-on module, see [Wi-Fi with a C6 / C5 module](#wi-fi-with-a-c6--c5-module).

### 2. Find the Hub's address

Every Hub has a name based on the last two bytes of its MAC address, for example `stamp4x-hub-bd45`. Use any of these to find it:

| Method | How |
| --- | --- |
| **mDNS name** | Open `http://stamp4x-hub-xxxx.local` (works on macOS, iOS, Linux with Avahi, and Windows 10+). |
| **Device Sniffer page** | Open the [Device Sniffer](https://m5stack.github.io/M5StamP4X-Hub-UserDemo/) in Chrome or Edge, connect the Hub by USB-C and click **USB Serial Sniff**. The page reads the Hub's address from the serial port and shows buttons to open it. |
| **Serial monitor** | Connect USB-C and open the serial port at 115200 baud. Every few seconds the Hub prints a line like `HUB_NET_READY mac=.. eth=192.168.0.102 sta=.. ap=.. mdns=stamp4x-hub-bd45.local url=http://192.168.0.102`. |
| **UDP discovery** | Send the text `M5HUB?` to UDP port 3232 (broadcast). The Hub replies with a JSON status. It also broadcasts that status every 10 s. |
| **Router** | Look for a DHCP client named `stamp4x-hub-xxxx` in your router's client list. |

The Device Sniffer page is served over HTTPS, so browsers block it from probing devices on the local network directly. USB serial is the reliable path there. Run the sniffer as a desktop app if you need subnet scanning (see [hub-sniffer](#device-sniffer)).

### 3. Sign in

Open the address in a browser. The default admin password is `12345678`. Change it under **System Settings → Admin password**. A factory reset restores the default.

## Wi-Fi with a C6 / C5 module

The Hub has no Wi-Fi radio of its own. Wi-Fi comes from an ESP32-C6 (or C5) module on the 20-pin SDIO connector, driven through ESP-Hosted. The official module is the [Stamp-AddOn C6 For P4 (A172)](https://docs.m5stack.com/en/products/sku/A172).

1. Power off the Hub, fit the C6 module, then power on. The firmware detects the module at boot. Ethernet keeps working whether or not a module is found.
2. The Hub starts an access point named `M5-P4X-Hub-XXXX`. It is an open network by default; the web console is still protected by the admin password.
3. Join that network from a phone or PC. Most devices open the console automatically (captive portal). Otherwise open `http://192.168.4.1`.
4. Optional: under **System Settings → Wi-Fi**, set an AP password or join your own router (**Connect to Wi-Fi Router**). In client mode the Hub gets a second address from your router. The sniffer and mDNS find it the same way as on Ethernet.

The C6 module must run ESP-Hosted slave firmware that matches the host side (`espressif/esp_hosted` 2.13.x). C5 support is experimental: the host image accepts a C5, but it has not been fully verified on hardware.

## Updating the firmware

### Over the network (OTA)

1. Get `stamp4x_hub.bin`, either from a release or by building it (below, output in `hub-firmware/build/`).
2. Open the console, go to **System Settings → Maintenance**, tick the confirmation box, choose **OTA Firmware** and select the `.bin` file.
3. The Hub writes the image to the inactive slot and reboots. Your saved port settings are kept.

From a script:

```bash
HUB=http://stamp4x-hub-xxxx.local
TOKEN=$(curl -s -X POST $HUB/api/v1/auth/login -H 'Content-Type: application/json' \
  -d '{"password":"12345678"}' | python3 -c 'import sys,json;print(json.load(sys.stdin)["token"])')
curl -X POST "$HUB/api/v1/system/ota?confirm=yes" \
  -H "Authorization: Bearer $TOKEN" -H 'Content-Type: application/octet-stream' \
  --data-binary @hub-firmware/build/stamp4x_hub.bin
```

The token is cleared when the Hub reboots, so sign in again afterwards.

### From a USB drive

Copy `stamp4x_hub.bin` to the root of a FAT-formatted USB drive and plug it into the Hub's USB-A port. In the console, turn on **USB-A Local Storage** (this takes over PORT.14), tick the confirmation box and choose **USB Offline OTA**.

### By USB cable (first flash or recovery)

```bash
cd hub-firmware
idf.py -p /dev/ttyACM0 flash
```

## Building

Requirements: ESP-IDF 6.1 or newer, Node.js 18+ and Python 3.

```bash
# 1. Build the web console
cd hub-web
npm install
npm run build

# 2. Embed it into the firmware and build
cd ../hub-firmware
source ~/esp/master/esp-idf/export.sh   # path to your ESP-IDF
python3 tools/pack_web.py               # generates main/web/web_assets_gen.cpp
idf.py build
```

`tools/build.sh` runs step 2 for you. `web_assets_gen.cpp` is generated, so it is not tracked in git. Run `pack_web.py` again after every web change.

Host-side unit tests for the portable code (config model, device catalog, Chain codec, resource planner):

```bash
cd hub-firmware
g++ -std=c++17 -Wall -Wextra -Werror -Iportable/include \
  portable/src/*.cpp portable/tests/test_main.cpp -o /tmp/ptest && /tmp/ptest
```

### Web console development

The mock server imitates a Hub, so you can work on the UI without hardware:

```bash
cd hub-web
node mock/server.mjs          # mock Hub on 127.0.0.1:8780
npm run dev                   # Vite on http://127.0.0.1:5174, proxies /api and /ws
```

## Device Sniffer

`hub-sniffer/` is a static page with no build step. It detects likely local /24 subnets automatically from USB, remembered addresses, WebRTC and gateway probes, then scans up to three of them. Enter a hostname, IP or /24 under **Enter address** to probe manually.

- **USB:** each click on **Find via USB** can attach another Hub; connected serial ports stay open at once.

- **GitHub Pages:** `.github/workflows/sniffer-pages.yml` publishes it on every push to `main` that touches `hub-sniffer/`. Enable it once under **Settings → Pages → Source: GitHub Actions**. The page is then at `https://m5stack.github.io/M5StamP4X-Hub-UserDemo/`.
- **Desktop app (Electron):** adds mDNS browsing (`_m5hub._tcp`), UDP discovery and subnet scanning without browser restrictions.

  ```bash
  cd hub-sniffer
  npm install
  npm start
  ```

## Port notes

- **PORT.13** shares the system I2C bus with the on-board INA226, M5IOE1 and M5PM1 (addresses 0x40, 0x4F, 0x6E).
- **PORT.14** shares G26/G27 with the USB-A port. Turning on USB-A storage takes over this port.
- **PORT.15** shares G3/G2 with the FPC display reset and touch interrupt.
- Up to 4 RGB strips get their own RMT channel; more strips share channels and refresh more slowly.

The console shows these warnings on the affected ports.

## Documentation

- [Network protocol (REST / WebSocket / discovery)](docs/protocol.md)
- [Architecture](docs/architecture.md)
- [Supported devices](docs/devices.md)
- [Python client example](docs/examples/hub_client.py)

## License

[MIT](LICENSE)
