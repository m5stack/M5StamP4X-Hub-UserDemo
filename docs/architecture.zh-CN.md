# StamP4X Hub 出厂固件架构

[English](architecture.md) | **中文**

固件工程在 `hub-firmware/`。Web 控制台在 `hub-web/`，构建时打包进固件 Flash。

## 运行路径

一块固件同时支持以太网和 ESP-Hosted。上电先启动 IP101GRI 以太网。无线探测在独立任务里进行：SDIO 上有 C6 或 C5 时启动 `M5-P4X-Hub-XXXX`，地址固定为 `192.168.4.1`，并由内置 DNS 回答 AP 客户端的查询，使手机打开本机页面。探测失败时只记录原因，以太网继续工作。DHCP 超时后回退到 `169.254.x.x`，便于网线直连电脑。

C5 和 C6 共用同一个主机镜像。构建时期望的从机是 C6。`esp_hosted` 中“从机型号不符就 assert”的检查被改为记录警告后继续，因此插入 C5 不会使主机崩溃。C5 的 RPC 是否与本版主机完全兼容仍需要在实机上确认。

## 分层

HTTP 和 WebSocket 都调用同一个 `invokeApi`。端口配置先经过 `planResources`：最多 5 路 UART/Chain、8 路 PWM/舵机、4 种不同 PWM 频率，以及 1 路额外硬件 I2C。其余 I2C 使用软件模拟。RGB 共用 4 路 RMT TX 通道；超过 4 路时共享通道，并在切换 GPIO 前依次执行 `rmt_disable`、`rmt_tx_switch_gpio` 和 `rmt_enable`。PORT.13 只能做 I2C，因为它与 M5PM1、M5IOE1、INA226 共用系统 I2C 总线。

配置以 schema 1 存在 NVS。导入配置时会先做资源规划，资源冲突会被直接拒绝。网络控制面只提供 HTTP REST 和 WebSocket。

## 轮询

一个快速任务 `port_fast` 每 50 ms 轮询 GPIO、ADC、PWM 和舵机端口。GPIO 输入配置双边沿中断；边沿中断会通知快速任务，使其立即再扫描一次快速端口。

每个端口有一个独立慢速任务 `port_slow_00` 到 `port_slow_15`。慢速任务每 100 ms 检查一次调度时间，轮询 Chain、I2C、UART 和 RGB 端口；正常间隔为 500 ms，并受端口的 `auto_read` 设置控制。慢速轮询连续失败 3 次后，下一次轮询退避到 2 秒后；成功后恢复 500 ms 间隔。

端口状态只在指标变化时标记为待发布。WebSocket 发布合并到最多每 100 ms 一次；设备动作和 GPIO 边沿可以强制发布。发布前会比较完整 JSON，内容未变化时不广播。

## 驱动

GPIO、ADC、PWM、舵机、原始 I2C、UART、WS2812/SK6812 和 M5 Chain 是内置驱动。I2C Unit 按上游寄存器实现，不把整套 M5UnitUnified 编进镜像。M5UnitUnified 已支持原生 ESP-IDF 和 `i2c_master_bus_handle_t`，但其子库会引入 M5HAL/M5Utility，容易与已占用系统 I2C 的 PM1、IOE1、INA226 冲突。因此 ENV、8Angle、8Encoder、4Relay、PaHub、ADC、RTC 等按官方寄存器表直接实现，设备编号与上游库对应。没有专用驱动的型号不会在目录中标成已有驱动。

Chain 帧格式与 [m5stack/M5Chain](https://github.com/m5stack/M5Chain) 一致：`AA 55 | 长度 | 索引 | 命令 | 数据 | 校验 | 55 AA`，115200 8N1。类型码来自 `ChainCommon.hpp`。
