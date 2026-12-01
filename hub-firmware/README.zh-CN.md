# StamP4X Hub 固件

[English](README.md) | **中文**

ESP-IDF 6.1，目标 `esp32p4`。一个镜像同时支持以太网，以及在启动时检测到 C6/C5 扩展模块后通过 ESP-Hosted 提供 Wi-Fi。

```bash
cd hub-web && npm install && npm run build
cd ../hub-firmware
source ~/esp/master/esp-idf/export.sh
python3 tools/pack_web.py      # embeds hub-web/dist into main/web/web_assets_gen.cpp
idf.py build
idf.py -p /dev/ttyACM0 flash
```

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `main/board/` | 板级初始化：M5PM1 电源、M5IOE1 IO 扩展器、系统 I2C、引脚映射 |
| `main/core/` | 端口引擎（每端口任务、资源规划）、REST/RPC API、配置存储、事件总线 |
| `main/devices/` | 端口驱动：GPIO、ADC、PWM/舵机、RGB（RMT 池）、I2C Unit、M5 Chain、UART |
| `main/net/` | 以太网、ESP-Hosted Wi-Fi AP/STA、mDNS、UDP 发现、强制门户 DNS |
| `main/system/` | 认证、功率遥测、USB-A 存储和离线 OTA |
| `main/web/` | HTTP 服务器、WebSocket、内嵌 Web 资源 |
| `portable/` | 与硬件无关的代码及主机单元测试 |
| `components/` | M5PM1、M5IOE1、INA226 和 IP101 PHY 驱动，扩展器 IAP 镜像 |

`CMakeLists.txt` 会修改 ESP-Hosted 主机驱动，使 C5 从机不会触发“从机芯片与构建目标不同”的 assert。

## ESP-Iris 调试

固件包含 `espressif/esp_iris`。要查看日志、状态和内存：

```bash
python3 managed_components/espressif__esp_iris/esp_iris.py web --usb-serial-jtag /dev/ttyACM0 --port 8444
```

打开 `http://127.0.0.1:8444/`。网关会占用串口；烧录或运行 `idf.py monitor` 前请先停止它。

协议、架构和设备列表在 [`../docs/`](../docs/)。
