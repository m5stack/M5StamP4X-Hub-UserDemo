# Grove / Chain 设备支持

[English](devices.md) | **中文**

`support` 来自固件设备目录 `GET /api/v1/devices/catalog`。目录中的 I2C 条目同时提供 `name`（产品/功能名）和独立的 `chip`（芯片/地址提示），旧配置里的 `m5.unit.env2`、`m5.unit.sht30` 会解析到 `m5.unit.env3`。

| 等级 | 含义 |
| --- | --- |
| driver | 固件里有专用读写实现 |
| protocol | 通用自定义协议编辑器，没有专用设备驱动 |

## 已实现驱动

- 端口协议：数字输入/输出、ADC（PORT.0–9）、PWM、舵机、I2C 扫描和原始读写、UART 透传。
- 数字输入/输出始终配置并暴露 A/B 两个引脚。输出写操作可用 `pin:"a"` / `pin:"b"` 只改一个脚；不带 `pin` 时两个脚同时写入；`level_a`、`level_b` 可独立控制。
- PWM：`{pin:"a"|"b", freq, duty}`。A/B 脚由端口设置选择；频率变化会重新分配 LEDC 定时器，运行时只热更新占空比。舵机固定 50 Hz。
- RGB：WS2812/SK6812，GRB/RGB/RGBW/GRBW，1–512 颗，常亮、彩虹、呼吸、流水、闪烁、渐变、逐像素。亮度按 0–255 缩放；`rgbw` 为 R,G,B,W，`grbw` 为 G,R,B,W（W 当前为 0）。
- 前 4 路 RGB 端口各使用一个 RMT TX 通道和 10 MHz WS2812 编码器。超过 4 路时额外灯带共享通道；共享发送前会执行 `rmt_disable` → `rmt_tx_switch_gpio` → `rmt_enable`，不会在 INIT 状态以外切换 GPIO。
- Chain：枚举、类型、固件版本，以及 Chain Encoder、Chain Angle、Chain Key、Chain Joystick、Chain ToF、Unit ChainBus、Chain Switch、Chain Pedal、Chain PIR、Chain MIC、Chain Buzzer、Unit 8Servos2、Chain Mono、Chain RGB、Chain ENV、Chain IMU、Chain DLight 的读取和原始命令。
- I2C Unit：Unit ENV III（SHT30 温湿度）、Unit ENV IV（SHT40）、AHT20 温湿度模块、Unit BPS（BMP280）、Unit ENV Pro（BME688）、Unit 10DoF 气压（SPA06）、Unit DLight（BH1750）、Unit CO2（SCD40）、Unit TVOC（SGP30）、Unit 8Angle、Unit 8Encoder、Unit 4Relay、Unit PaHub、Unit ADC（ADS1115）、Unit RTC（BM8563）。下拉列表显示 Unit 名称，芯片和地址作为副标题。
- I2C 无应答时，`metrics.found` 返回最近一次扫描到的地址，`metrics.error` 会给出期望地址和总线上实际存在的设备。扫描最多每 5 秒执行一次。
- SPA06 使用 SPA06-003/SPL06 兼容系数补偿，地址 0x76/0x77，ID 寄存器 0x0D 应为 0x1x，输出 `temperature_c`、`pressure_hpa`。
- ENV Pro 使用 BME688 强制模式（320 °C/150 ms），地址 0x77/0x76，输出 `temperature_c`、`humidity`、`pressure_hpa`、`gas_kohm`（气体数据有效且稳定时）。

Chain 设备 `metrics.devices[]` 的公共字段为 `index`、`type`、`name`、`firmware`、`brightness`、`online`、`events`；非显示类设备另有 `color`。`events` 最新在前，最多 12 条，每条形如：

```json
{"ts_ms":123456,"key":"single","value":0,"raw":0}
```

事件 key 只使用 `single`、`double`、`long`、`open`、`closed`、`sound_high`、`sound_low`、`motion`、`motion_clear`、`pedal_on`、`pedal_off`、`lux_low`、`lux_high`、`restored`、`env`、`imu`、`unknown`。数值变化和下发命令不会生成事件。顶层 `metrics.now_ms` 与 `ts_ms` 使用同一个 `esp_timer` 毫秒时钟。

Chain 支持的动作：`rgb`、`brightness`、`clear_events`、`command`、`reset`（Encoder 0x13）、`direction`（Encoder SET 0x15 / Angle SET 0x32 / Switch SET 0x32）、`buzzer`（手动模式、频率、占空比、开关）、`display`（类型 13/14）、`params`、`param`。

寄存器和命令对照的上游仓库：

- https://github.com/m5stack/M5UnitUnified
- https://github.com/m5stack/M5Unit-ENV
- https://github.com/m5stack/M5Unit-8Angle
- https://github.com/m5stack/M5Unit-8Encoder
- https://github.com/m5stack/M5Unit-RELAY
- https://github.com/m5stack/M5Chain

M5UnitUnified 可以在 ESP-IDF 5.1+ 下编译，也接受 `i2c_master_bus_handle_t`。本固件没有把它整包链进来：子库还会拉入 M5HAL/M5Utility，并且容易与已经占用系统 I2C 的 PM1、IOE1、INA226 冲突。上面的 Unit 改为按这些库的寄存器直接驱动。新增一个简单 Unit 时，优先加一条寄存器描述，而不是再嵌一套 Arduino 适配层。

## 预设

Button、Dual Button、PIR、Relay、Limit、Hall、Light、Angle、Earth、Buzzer、Fan、Vibrator、Laser。它们不需要专用芯片驱动，选中后会落到对应的 GPIO、ADC 或 PWM 模式。

## 端口限制

- PORT.12：G37/G38 是 UART0，上电时 ROM 会从 G37 打日志。
- PORT.13：只能 I2C，地址 `0x40`、`0x4F`、`0x6E` 保留。
- PORT.14：G26/G27 与 USB D-/D+ 共用。
- PORT.15：G2/G3 与 FPC 复位和触摸中断共用。
- 同时最多 5 路 UART 或 Chain，8 路 PWM/舵机，4 种不同 PWM 频率。
- RMT 有 4 个 TX 通道；超过 4 路 RGB 时额外灯带共享通道并顺序刷新。
