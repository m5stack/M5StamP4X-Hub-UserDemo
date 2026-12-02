# M5StamP4X Hub 用户示例

[English](README.md) | **中文**

**M5StamP4X Hub（SKU C163）** 的出厂固件和 网页控制台。该设备是基于 ESP32-P4 的开发板，带 16 个 Grove 端口、10/100 以太网，以及可选的 ESP32-C6/C5 Wi-Fi 扩展模块。

固件在板端直接提供浏览器 网页控制台。无需安装软件即可配置每个端口、读取传感器和驱动输出。

| 目录 | 内容 |
| --- | --- |
| `hub-firmware/` | ESP32-P4 的 ESP-IDF 6.1 固件 |
| `hub-web/` | Preact + Vite 网页控制台，构建时嵌入固件 |
| `hub-sniffer/` | 设备查找页面，发布到 GitHub Pages，也可作为桌面应用运行 |
| `docs/` | 协议、架构和支持的设备 |

## 功能

- 16 个 Grove 端口，每个端口可独立切换 5 V 供电，并带 INA226 功率遥测。
- 端口模式：数字输入/输出、PWM、舵机、ADC、I2C、UART、RGB 灯带、M5 Chain。
- RGB 灯带：WS2812 / SK6812，GRB / RGB / GRBW / RGBW 顺序，颜色、亮度、速度和效果。
- M5 Chain：总线枚举；Encoder、Angle、Key、Joystick、ToF、Switch、Pedal、PIR、MIC、Buzzer、8Servos2、Mono、RGB 矩阵、ENV、IMU 和 DLight 的读数、事件与设备设置。
- I2C Unit：ENV III / IV / Pro、BPS、DLight、CO2、TVOC、8Angle、8Encoder、4Relay、PaHub、ADC、RTC，以及可编辑的自定义寄存器协议。
- 网络：以太网 DHCP（回退到链路本地 `169.254.x.x`）、通过 C6/C5 扩展模块提供 Wi-Fi AP 和 Wi-Fi 客户端、mDNS、UDP 发现。
- 用自己的代码控制：HTTP REST 和 WebSocket API，见 [docs/protocol.zh-CN.md](docs/protocol.zh-CN.md)。
- 通过网络或 U 盘更新固件。

## 开始使用

### 1. 连接 Hub

使用任一连接方式：

- **以太网：** 将 Hub 接入路由器或交换机。它通过 DHCP 获取地址。直连 PC 也可工作；此时 Hub 使用 `169.254.x.x` 地址。
- **Wi-Fi AP：** 需要 C6 或 C5 扩展模块，见[使用 C6 / C5 模块的 Wi-Fi](#使用-c6--c5-模块的-wi-fi)。

### 2. 查找 Hub 地址

每个 Hub 的名称基于其 MAC 地址最后两个字节，例如 `stamp4x-hub-bd45`。可用以下任一方式查找：

| 方式 | 操作 |
| --- | --- |
| **mDNS 名称** | 打开 `http://stamp4x-hub-xxxx.local`（适用于 macOS、iOS、安装 Avahi 的 Linux 和 Windows 10+）。 |
| **Device Sniffer 页面** | 在 Chrome 或 Edge 中打开 [Device Sniffer](https://m5stack.github.io/M5StamP4X-Hub-UserDemo/)，用 USB-C 连接 Hub，然后点击 **USB Serial Sniff**。页面从串口读取 Hub 地址，并显示打开地址的按钮。 |
| **串口监视器** | 连接 USB-C，以 115200 波特率打开串口。Hub 每隔几秒打印一行类似 `HUB_NET_READY mac=.. eth=192.168.0.102 sta=.. ap=.. mdns=stamp4x-hub-bd45.local url=http://192.168.0.102` 的内容。 |
| **UDP 发现** | 向 UDP 端口 3232 发送文本 `M5HUB?`（广播）。Hub 用 JSON 状态回复。它也会每 10 秒广播一次该状态。 |
| **路由器** | 在路由器的客户端列表中查找名为 `stamp4x-hub-xxxx` 的 DHCP 客户端。 |

Device Sniffer 页面通过 HTTPS 提供，因此浏览器会阻止它直接探测本地网络上的设备。USB 串口是这种情况下可靠的路径。如需扫描子网，请将 sniffer 作为桌面应用运行（见[设备嗅探器](#设备嗅探器)）。

### 3. 登录

在浏览器中打开地址。默认管理员密码为 `12345678`。在 **System Settings → Admin password** 中修改。恢复出厂设置会恢复默认密码。

## 使用 C6 / C5 模块的 Wi-Fi

Hub 自身没有 Wi-Fi 射频。Wi-Fi 来自 20 针 SDIO 连接器上的 ESP32-C6（或 C5）模块，由 ESP-Hosted 驱动。官方模块为 [Stamp-AddOn C6 For P4 (A172)](https://docs.m5stack.com/en/products/sku/A172)。

1. 关闭 Hub，安装 C6 模块，然后重新上电。固件会在启动时检测该模块。无论是否找到模块，以太网都继续工作。
2. Hub 启动名为 `M5-P4X-Hub-XXXX` 的接入点。默认是开放网络；网页控制台 仍由管理员密码保护。
3. 用手机或 PC 加入该网络。多数设备会自动打开控制台（强制门户）。否则打开 `http://192.168.4.1`。
4. 可选：在 **System Settings → Wi-Fi** 中设置 AP 密码，或连接自己的路由器（**Connect to Wi-Fi Router**）。客户端模式下 Hub 会从路由器获取第二个地址。sniffer 和 mDNS 可像在以太网上一样找到它。

C6 模块必须运行与主机端匹配的 ESP-Hosted 从机固件（`espressif/esp_hosted` 2.13.x）。C5 支持为实验性：主机镜像接受 C5，但尚未在硬件上完整验证。

## 更新固件

### 通过网络（OTA）

1. 获取 `stamp4x_hub.bin`，可来自发布版本或自行构建（见下文，输出在 `hub-firmware/build/`）。
2. 打开控制台，进入 **System Settings → Maintenance**，勾选确认框，选择 **OTA Firmware** 并选择 `.bin` 文件。
3. Hub 将镜像写入非活动分区并重启。已保存的端口设置会保留。

通过脚本更新：

```bash
HUB=http://stamp4x-hub-xxxx.local
TOKEN=$(curl -s -X POST $HUB/api/v1/auth/login -H 'Content-Type: application/json' \
  -d '{"password":"12345678"}' | python3 -c 'import sys,json;print(json.load(sys.stdin)["token"])')
curl -X POST "$HUB/api/v1/system/ota?confirm=yes" \
  -H "Authorization: Bearer $TOKEN" -H 'Content-Type: application/octet-stream' \
  --data-binary @hub-firmware/build/stamp4x_hub.bin
```

Hub 重启后登录 token 会清除，因此之后需要重新登录。

### 通过 U 盘

将 `stamp4x_hub.bin` 复制到 FAT 格式 U 盘的根目录，然后插入 Hub 的 USB-A 端口。在控制台中打开 **USB-A Local Storage**（这会占用 PORT.14），勾选确认框并选择 **USB Offline OTA**。

### 通过 USB 线（首次烧录或恢复）

```bash
cd hub-firmware
idf.py -p /dev/ttyACM0 flash
```

## 构建

要求：ESP-IDF 6.1 或更高版本、Node.js 18+ 和 Python 3。

```bash
# 1. Build the 网页控制台
cd hub-web
npm install
npm run build

# 2. Embed it into the firmware and build
cd ../hub-firmware
source ~/esp/master/esp-idf/export.sh   # path to your ESP-IDF
python3 tools/pack_web.py               # generates main/web/web_assets_gen.cpp
idf.py build
```

`tools/build.sh` 会执行第 2 步。`web_assets_gen.cpp` 是生成文件，因此不纳入 git。每次修改网页后都要重新运行 `pack_web.py`。

便携代码的主机单元测试（配置模型、设备目录、Chain 编解码器、资源规划器）：

```bash
cd hub-firmware
g++ -std=c++17 -Wall -Wextra -Werror -Iportable/include \
  portable/src/*.cpp portable/tests/test_main.cpp -o /tmp/ptest && /tmp/ptest
```

### 网页控制台 开发

mock server 模拟 Hub，因此无需硬件即可开发 UI：

```bash
cd hub-web
node mock/server.mjs          # mock Hub on 127.0.0.1:8780
npm run dev                   # Vite on http://127.0.0.1:5174, proxies /api and /ws
```

## 设备嗅探器

`hub-sniffer/` 是无构建步骤的静态页面。它会根据 USB、已记住的地址、WebRTC 和网关探测自动识别可能的本地 /24 网段，并依次扫描最多 3 个网段；也可在**手动输入地址**中填写主机名、IP 或 /24 网段进行探测。

- **USB：** 每次点击**通过 USB 查找**都可以再连接一个 Hub，多个串口会同时保持打开。

- **GitHub Pages：** `.github/workflows/sniffer-pages.yml` 会在每次推送到 `main` 且涉及 `hub-sniffer/` 时发布它。首次使用时在 **Settings → Pages → Source: GitHub Actions** 启用。页面地址为 `https://m5stack.github.io/M5StamP4X-Hub-UserDemo/`。
- **桌面应用（Electron）：** 增加 mDNS 浏览（`_m5hub._tcp`）、UDP 发现和不受浏览器限制的子网扫描。

  ```bash
  cd hub-sniffer
  npm install
  npm start
  ```

## 端口说明

- **PORT.13** 与板载 INA226、M5IOE1 和 M5PM1 共用系统 I2C 总线（地址 0x40、0x4F、0x6E）。
- **PORT.14** 的 G26/G27 与 USB-A 端口共用。打开 USB-A 存储会占用该端口。
- **PORT.15** 的 G3/G2 与 FPC 显示屏复位和触摸中断共用。
- 最多 4 路 RGB 灯带拥有独立 RMT 通道；更多灯带共享通道，刷新会更慢。

控制台会在受影响的端口上显示这些警告。

## 文档

- [网络协议（REST / WebSocket / 发现）](docs/protocol.zh-CN.md)
- [架构](docs/architecture.zh-CN.md)
- [支持的设备](docs/devices.zh-CN.md)
- [Python 客户端示例](docs/examples/hub_client.py)

## 许可证

[MIT](LICENSE)
