# StamP4X Hub 网络协议

[English](protocol.md) | **中文**

基地址 `http://<device>/api/v1`。成功响应带 `"ok": true`。失败响应带 `ok: false`、`code` 和 `error`。

管理密码出厂默认为 `12345678`（恢复出厂后也回到这个值），可用 `POST /auth/change` 修改。默认只有 `system.info`、`auth.login`、`network.get`、`devices.catalog` 不要求认证。打开 `open_port_api` 后，端口读取和控制方法（`ports.get`、`ports.state`、`ports.get_one`、`ports.set`、`ports.action`、`ports.power_off_all`）也不要求认证。其他接口都要带 `Authorization: Bearer <token>`。

## 发现设备

- Wi-Fi AP：`192.168.4.1`，SSID `M5-P4X-Hub-XXXX`，开放网络（不加密），由管理密码保护接口。
- mDNS：`stamp4x-hub-xxxx.local`，服务 `_http._tcp` 和 `_m5hub._tcp`。
- UDP 3232：约每 10 秒向上位机广播 JSON；收到 `M5HUB?` 后单播回复。
- USB Serial/JTAG 周期性输出一行 `HUB_NET_READY mac=.. eth=.. sta=.. ap=.. mdns=.. url=..`。
- 网段扫描：对 `/api/v1/info` 发 HTTP 请求，`sku` 为 `C163`。

## REST

| 方法 | 路径 | API 方法 |
| --- | --- | --- |
| GET | `/info` | `system.info` |
| GET | `/state`、`/ports` | `ports.get` |
| PUT | `/ports/{id}` | `ports.set` |
| POST | `/ports/{id}/action` | `ports.action` |
| POST | `/ports/power-off-all` | `ports.power_off_all`（一键关闭 16 路 5V 供电） |
| GET | `/network` | `network.get` |
| PUT | `/network` | `network.set` |
| GET | `/devices/catalog` | `devices.catalog` |
| GET | `/power` | `power.get` |
| POST | `/auth/login` | `auth.login`，`{"password":"..."}` 返回 `token` |
| POST | `/auth/change` | `auth.change`，`{"current":"...","password":"..."}`，新密码至少 6 位 |
| GET | `/config/export` | `config.export` |
| POST | `/config/import` | `config.import` |
| POST | `/rpc` | 请求体里的 `method` |
| POST | `/system/reboot` | `system.reboot`，需要 `{"confirm":"yes"}` |
| POST | `/system/factory-reset` | `system.factory_reset`，需要 `{"confirm":"yes"}` |
| POST | `/system/ota?confirm=yes` | 原始固件二进制 |

端口配置示例：

```json
{"id":0,"power":true,"mode":"rgb","device":"port.rgb","settings":{"count":16,"effect":"rainbow","brightness":64,"color":"#00aaff"}}
```

模式：`off`、`gpio_in`、`gpio_out`、`pwm`、`servo`、`adc`、`i2c`、`uart`、`rgb`、`chain`。

## WebSocket `/ws`

```json
{"type":"rpc","id":1,"method":"ports.action","params":{"id":0,"action":"scan"},"token":""}
```

设备推送：

```json
{"type":"event","topic":"ports","data":[]}
{"type":"event","topic":"power","data":{"ready":true,"bus_mv":12000,"current_ua":150000,"power_uw":1800000}}
```


## 端口动作与指标

`POST /ports/{id}/action` 的动作由当前驱动决定。常用示例：

```json
{"action":"write","pin":"a","level":1}
{"action":"write","level_a":1,"level_b":0}
{"action":"duty","duty":35}
{"action":"pixels","pixels":[[255,0,0],[0,255,0]]}
{"action":"buzzer","on":true,"freq":1200,"duty":50}
{"action":"clear_events"}
{"action":"command","index":1,"cmd":251,"data":[]}
```

GPIO 输出始终同时配置 A/B 两脚。`pin:"a"` 或 `pin:"b"` 只写选定引脚；不传 `pin` 时两脚一起写。`level_a`、`level_b` 可独立写入。

PWM 配置使用 `settings.freq` 重新分配 LEDC 定时器；运行时 `duty` 可热更新，频率变化应通过 `PUT /ports/{id}` 更新设置。PWM 指标包含 `pin`（`a`/`b`）和 `gpio`（实际 GPIO 号）。舵机固定 50 Hz。

I2C 设备无应答时返回类似：

```json
{"error":"0x41 无响应（总线上：0x77）","found":[119]}
{"error":"0x41 无响应（总线上没有设备，检查线缆和 5V 供电）","found":[]}
```

设备目录中每条 I2C 记录有独立 `chip` 字段。例如 `name:"Unit ENV III"`、`chip:"SHT30 + QMP6988 · 0x44/0x70"`；`name:"Unit 8Encoder"`、`chip:"STM32 · 0x41"`。旧 id `m5.unit.env2`、`m5.unit.sht30` 保留为 `m5.unit.env3` 的别名。

I2C Unit 专项动作成功时，`response` 返回该设备的最新指标：

| 设备 | 动作 | 参数 |
| --- | --- | --- |
| Unit 4Relay | `relay` | `relay`（低 4 位继电器掩码，保留 LED 高 4 位） |
| Unit 4Relay | `toggle` | `channel` 0–3 |
| Unit 4Relay | `set` | `channel` 0–3、`on` |
| Unit 8Encoder | `reset` / `reset_all` | `index` 0–7（`reset_all` 不需要） |
| Unit 8Encoder | `rgb` | `index` 0–8、`r`、`g`、`b` |
| Unit 8Angle | `rgb` | `index` 0–8、`r`、`g`、`b`、可选 `bright` 0–100 |
| Unit 8Angle | `rgb_all` | `r`、`g`、`b`、可选 `bright` 0–100 |
| Unit PaHub | `channel` | `channel` 0–5 |
| Unit ADC | `channel` / `gain` | `channel` 0–3、`gain` |
| Unit RTC | `time` | `time`，格式 `2026-11-18T10:00:00` |
| Unit RTC | `sync` | `epoch` Unix 秒、可选 `tz_min`（默认 480，即 UTC+8） |

4Relay 指标包含 `relay`（0–15 掩码）和 `relays`（4 个 0/1）。8Encoder 指标包含 8 路 `button`（0 表示按下）、`switch` 和 8 路 `count`。8Angle 灯效寄存器为每个 LED 4 字节 `R,G,B,bright`，单灯步长为 4。


Chain `metrics` 顶层包含 `ready`、`now_ms`、`devices`。每个设备包含 `index`、`type`、`name`、`firmware`、`brightness`、`online`、`events`，并按类型增加真实读数；非显示类设备另有 `color`。`events` 最新在前、最多 12 条：

```json
{"ts_ms":123456,"key":"single","value":0,"raw":0}
```

`ts_ms` 与顶层 `now_ms` 使用同一个 `esp_timer` 毫秒时钟。事件按设备类型解码：Key、Encoder、Joystick（类型 1、3、4）在 family `0x00` 下用值 0–2 表示 `single`/`double`/`long`；Pedal（类型 8）在 family `0x00` 值 0 时为 `single`，在 family `0x04` 时为 `pedal_off`/`pedal_on`；Switch（类型 7）在 family `0x04` 时为 `open`/`closed`；MIC（类型 10）在 family `0x03` 时为 `sound_low`/`sound_high`；PIR（类型 9）在 family `0x05` 时为 `motion_clear`/`motion`；DLight（类型 17）在值 0/1 时为 `lux_low`/`lux_high`，在值 2/3 时为 `restored`；ENV（类型 15）和 IMU（类型 16）的 key 分别为 `env`/`imu`。未识别事件为 `unknown`。值变化和命令下发不生成事件。

Chain 动作支持 `display`、`rgb`、`brightness`、`clear_events`、`command`、`reset`、`direction`、`buzzer`、`params`、`param`：

```json
{"action":"direction","index":1,"value":1,"save":false}
{"action":"buzzer","index":5,"on":true,"freq":1200,"duty":50}
{"action":"params","index":1}
{"action":"param","index":1,"key":"thresh","value":500}
```

`params` 按设备类型返回 `params` 数组，每项包含 `key`、`label`、`unit`、`options`、`min`、`max`、`value`。读取失败的单项 `value` 为 `null` 并带 `error:"读取失败"`。`param` 会校验范围和取值后写入，再返回同一份最新参数列表；下限/上限成对参数会自动读出另一侧并一起写回。

### Chain Mono / RGB 显示屏

类型 13（Mono）和 14（RGB）有 8×8 矩阵显示屏，但没有指示灯。对这两类设备调用顶层 `rgb` 会返回 `Chain Mono 没有指示灯；请使用 display 的 buffer/pixel/char/scroll 操作`（RGB 设备对应 `Chain RGB`），调用顶层 `brightness` 会返回 `Chain Mono 没有指示灯；显示亮度请使用 display op=brightness`（RGB 设备对应 `Chain RGB`）。显示亮度请使用 `display` 的 `brightness` 操作。两类设备的参数列表也不包含通用 `led` / `ledBri` 指示灯参数。

所有 `display` 写操作成功后都会重新读取并返回完整的 `display` 数据：

```json
{"mode":0,"brightness":64,"rotation":0,"pixels":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"scroll":{"text":"Hi","dir":0,"mode":1,"interval_ms":100,"color":63488,"running":true}}
```

- `pixels` 固定为 64 项，按行优先的 8×8 像素顺序。RGB 项是 0–65535 的 RGB565 整数；Mono 项是 0/1。
- `scroll.color` 仅 RGB 返回；Mono 的滚动接口没有颜色字段。`scroll.running` 在设备状态为 running 时为 `true`。
- RGB 亮度范围为 0–100，Mono 为 0–7。

```json
{"action":"display","index":1,"op":"read"}
{"action":"display","index":1,"op":"buffer","pixels":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0]}
{"action":"display","index":1,"op":"pixel","x":0,"y":0,"color":63488}
{"action":"display","index":1,"op":"char","ch":"A","x":0,"y":0,"color":2016}
{"action":"display","index":1,"op":"scroll","text":"HELLO","dir":0,"mode":1,"interval_ms":120,"color":0}
{"action":"display","index":1,"op":"scroll_state","running":false}
{"action":"display","index":1,"op":"clear"}
{"action":"display","index":1,"op":"mode","value":0}
{"action":"display","index":1,"op":"brightness","value":64}
{"action":"display","index":1,"op":"rotation","value":0}
```

`buffer` / `pixel` / `char` 会先切到像素模式（0x10=0），`scroll` 会先切到滚动文字模式（0x10=1）。`text` 必须为 1–32 个可打印 ASCII 字符。`dir` 为 0–3，`mode` 为 0 单次 / 1 循环 / 2 往返。`scroll_state` 也接受可选的 `state`：0 running、1 paused、2 idle；只传 `running` 时，`true` 映射为 running，`false` 映射为 paused。

### Chain Joystick

Joystick 指标保留 `x`、`y`，它们是 0x30 返回的 16 位 ADC 原值（0–65535；参考 Web UI 用 `x/65535`、`y/65535` 归一化到 0–1）。同时返回 0x35 的映射值：

```json
{"x":32768,"y":32768,"x_map":0,"y_map":0,"button":0}
```

`x_map` / `y_map` 是有符号 int8，范围 -128–127，中心为 0。`x` / `y` 的语义没有改变。
