# StamP4X Hub Network Protocol

**English** | [中文](protocol.zh-CN.md)

Base URL: `http://<device>/api/v1`. Successful responses include `"ok": true`. Failed responses include `ok: false`, `code` and `error`.

The admin password defaults to `12345678` and returns to this value after a factory reset. Use `POST /auth/change` to change it. By default, only `system.info`, `auth.login`, `network.get` and `devices.catalog` do not require authentication. When `open_port_api` is enabled, the port read and control methods (`ports.get`, `ports.state`, `ports.get_one`, `ports.set`, `ports.action`, `ports.power_off_all`) also do not require authentication. All other endpoints require `Authorization: Bearer <token>`.

## Device discovery

- Wi-Fi AP: `192.168.4.1`, SSID `M5-P4X-Hub-XXXX`, open network (no encryption); the admin password protects the API.
- mDNS: `stamp4x-hub-xxxx.local`, services `_http._tcp` and `_m5hub._tcp`.
- UDP 3232: broadcasts JSON to the host about every 10 seconds; replies by unicast after receiving `M5HUB?`.
- USB Serial/JTAG periodically prints one line `HUB_NET_READY mac=.. eth=.. sta=.. ap=.. mdns=.. url=..`.
- Subnet scan: send an HTTP request to `/api/v1/info`; `sku` is `C163`.

## REST

| Method | Path | API method |
| --- | --- | --- |
| GET | `/info` | `system.info` |
| GET | `/state`, `/ports` | `ports.get` |
| PUT | `/ports/{id}` | `ports.set` |
| POST | `/ports/{id}/action` | `ports.action` |
| POST | `/ports/power-off-all` | `ports.power_off_all` (turns off all 16 5V supplies) |
| GET | `/network` | `network.get` |
| PUT | `/network` | `network.set` |
| GET | `/devices/catalog` | `devices.catalog` |
| GET | `/power` | `power.get` |
| POST | `/auth/login` | `auth.login`; `{"password":"..."}` returns `token` |
| POST | `/auth/change` | `auth.change`; `{"current":"...","password":"..."}` with a new password of at least 6 characters |
| GET | `/config/export` | `config.export` |
| POST | `/config/import` | `config.import` |
| POST | `/rpc` | `method` in the request body |
| POST | `/system/reboot` | `system.reboot`; requires `{"confirm":"yes"}` |
| POST | `/system/factory-reset` | `system.factory_reset`; requires `{"confirm":"yes"}` |
| POST | `/system/ota?confirm=yes` | Raw firmware binary |

Port configuration example:

```json
{"id":0,"power":true,"mode":"rgb","device":"port.rgb","settings":{"count":16,"effect":"rainbow","brightness":64,"color":"#00aaff"}}
```

Modes: `off`, `gpio_in`, `gpio_out`, `pwm`, `servo`, `adc`, `i2c`, `uart`, `rgb`, `chain`.

## WebSocket `/ws`

```json
{"type":"rpc","id":1,"method":"ports.action","params":{"id":0,"action":"scan"},"token":""}
```

Device pushes:

```json
{"type":"event","topic":"ports","data":[]}
{"type":"event","topic":"power","data":{"ready":true,"bus_mv":12000,"current_ua":150000,"power_uw":1800000}}
```


## Port actions and metrics

`POST /ports/{id}/action` actions depend on the active driver. Common examples:

```json
{"action":"write","pin":"a","level":1}
{"action":"write","level_a":1,"level_b":0}
{"action":"duty","duty":35}
{"action":"pixels","pixels":[[255,0,0],[0,255,0]]}
{"action":"buzzer","on":true,"freq":1200,"duty":50}
{"action":"clear_events"}
{"action":"command","index":1,"cmd":251,"data":[]}
```

GPIO output always configures both A/B pins. `pin:"a"` or `pin:"b"` writes only the selected pin; omit `pin` to write both pins. `level_a` and `level_b` can be written independently.

PWM configuration reallocates a LEDC timer from `settings.freq`; `duty` can be hot-updated at runtime, and frequency changes should update settings through `PUT /ports/{id}`. PWM metrics include `pin` (`a`/`b`) and `gpio` (actual GPIO number). Servos are fixed at 50 Hz.

When an I2C device does not respond, the result is similar to:

```json
{"error":"0x41 无响应（总线上：0x77）","found":[119]}
{"error":"0x41 无响应（总线上没有设备，检查线缆和 5V 供电）","found":[]}
```

Each I2C entry in the device catalog has a separate `chip` field. For example, `name:"Unit ENV III"`, `chip:"SHT30 + QMP6988 · 0x44/0x70"`; `name:"Unit 8Encoder"`, `chip:"STM32 · 0x41"`. The legacy ids `m5.unit.env2` and `m5.unit.sht30` are retained as aliases of `m5.unit.env3`.

When an I2C Unit-specific action succeeds, `response` returns the latest metrics for that device:

| Device | Action | Parameters |
| --- | --- | --- |
| Unit 4Relay | `relay` | `relay` (low 4 bits are the relay mask; high 4 LED bits are preserved) |
| Unit 4Relay | `toggle` | `channel` 0–3 |
| Unit 4Relay | `set` | `channel` 0–3, `on` |
| Unit 8Encoder | `reset` / `reset_all` | `index` 0–7 (`reset_all` does not need it) |
| Unit 8Encoder | `rgb` | `index` 0–8, `r`, `g`, `b` |
| Unit 8Angle | `rgb` | `index` 0–8, `r`, `g`, `b`, optional `bright` 0–100 |
| Unit 8Angle | `rgb_all` | `r`, `g`, `b`, optional `bright` 0–100 |
| Unit PaHub | `channel` | `channel` 0–5 |
| Unit ADC | `channel` / `gain` | `channel` 0–3, `gain` |
| Unit RTC | `time` | `time`, format `2026-11-18T10:00:00` |
| Unit RTC | `sync` | `epoch` in Unix seconds, optional `tz_min` (default 480, UTC+8) |

4Relay metrics include `relay` (0–15 mask) and `relays` (four 0/1 values). 8Encoder metrics include eight `button` values (0 means pressed), `switch` and eight `count` values. The 8Angle LED register uses 4 bytes per LED, `R,G,B,bright`, with a stride of 4 bytes per LED.


The top level of Chain `metrics` contains `ready`, `now_ms` and `devices`. Each device contains `index`, `type`, `name`, `firmware`, `brightness`, `online` and `events`, plus live readings for its type; non-display devices also have `color`. `events` are newest first and limited to 12:

```json
{"ts_ms":123456,"key":"single","value":0,"raw":0}
```

`ts_ms` and the top-level `now_ms` use the same `esp_timer` millisecond clock. Events are decoded by device type: Key, Encoder and Joystick (types 1, 3 and 4) use family `0x00` with values 0–2 for `single`/`double`/`long`; Pedal (type 8) uses family `0x00` value 0 for `single` and family `0x04` for `pedal_off`/`pedal_on`; Switch (type 7) uses family `0x04` for `open`/`closed`; MIC (type 10) uses family `0x03` for `sound_low`/`sound_high`; PIR (type 9) uses family `0x05` for `motion_clear`/`motion`; DLight (type 17) maps values 0/1 to `lux_low`/`lux_high` and values 2/3 to `restored`; ENV (type 15) and IMU (type 16) use the keys `env`/`imu`. Unrecognized events use `unknown`. Value changes and issued commands do not generate events.

Chain actions support `display`, `rgb`, `brightness`, `clear_events`, `command`, `reset`, `direction`, `buzzer`, `params` and `param`:

```json
{"action":"direction","index":1,"value":1,"save":false}
{"action":"buzzer","index":5,"on":true,"freq":1200,"duty":50}
{"action":"params","index":1}
{"action":"param","index":1,"key":"thresh","value":500}
```

`params` returns a `params` array for the device type. Each item contains `key`, `label`, `unit`, `options`, `min`, `max` and `value`. A failed individual read has `value` set to `null` and includes `error:"读取失败"`. `param` validates the range and value, writes the parameter and returns the same latest parameter list; paired lower/upper limits automatically read the other side and write both back.

### Chain Mono / RGB displays

Types 13 (Mono) and 14 (RGB) have an 8×8 matrix display but no indicator LED. Calling top-level `rgb` on either type returns `Chain Mono 没有指示灯；请使用 display 的 buffer/pixel/char/scroll 操作` (`Chain RGB` for RGB devices). Calling top-level `brightness` returns `Chain Mono 没有指示灯；显示亮度请使用 display op=brightness` (`Chain RGB` for RGB devices). Use the `display` `brightness` operation for display brightness. The parameter list for both types also omits the common `led` / `ledBri` indicator parameters.

Every successful `display` write reads and returns the complete `display` data:

```json
{"mode":0,"brightness":64,"rotation":0,"pixels":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"scroll":{"text":"Hi","dir":0,"mode":1,"interval_ms":100,"color":63488,"running":true}}
```

- `pixels` always contains 64 entries in row-major 8×8 pixel order. RGB entries are RGB565 integers from 0 to 65535; Mono entries are 0/1.
- `scroll.color` is returned only for RGB. The Mono scroll interface has no color field. `scroll.running` is `true` when the device state is running.
- RGB brightness ranges from 0 to 100; Mono ranges from 0 to 7.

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

`buffer` / `pixel` / `char` first switch to pixel mode (0x10=0), and `scroll` first switches to scrolling-text mode (0x10=1). `text` must be 1–32 printable ASCII characters. `dir` is 0–3; `mode` is 0 once / 1 loop / 2 bounce. `scroll_state` also accepts an optional `state`: 0 running, 1 paused, 2 idle; when only `running` is supplied, `true` maps to running and `false` maps to paused.

### Chain Joystick

Joystick metrics retain `x` and `y`, the 16-bit raw ADC values returned by 0x30 (0–65535; the web UI normalizes them to 0–1 with `x/65535` and `y/65535`). They also include the mapped values from 0x35:

```json
{"x":32768,"y":32768,"x_map":0,"y_map":0,"button":0}
```

`x_map` / `y_map` are signed int8 values from -128 to 127, centered at 0. The meaning of `x` / `y` is unchanged.
