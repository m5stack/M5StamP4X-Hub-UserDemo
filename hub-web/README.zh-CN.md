# StamP4X Hub Web Console

[English](README.md) | **中文**

Preact + Vite 控制台，由 Hub 固件从板端提供。

## 开发

```bash
npm install
node mock/server.mjs           # mock Hub on 127.0.0.1:8780
npm run dev -- --host 127.0.0.1
```

打开 `http://127.0.0.1:5174`。Vite 将 `/api` 和 `/ws` 代理到 mock Hub。要连接真实 Hub，请修改 `vite.config.ts` 中的代理目标。

## 构建

```bash
npm run build
```

输出到 `dist/`。`../hub-firmware/tools/pack_web.py` 会压缩它并嵌入固件。

## 页面

- **Ports：** 3D 板模型，每侧 8 张端口卡。点击卡片打开检查器，可查看设置、实时读数和控制项。
- **Network：** 以太网、Wi-Fi AP/STA、mDNS、UDP、USB 串口和 HTTP 状态。
- **Power：** INA226 读数、电流趋势、全部 16 个端口的 5 V 开关。
- **System：** 固件信息、配置导入/导出、管理员密码、API token、OTA、重启、恢复出厂设置。

## 行为

- 端口状态通过 WebSocket 到达。socket 断开时，页面会重连，并在此期间每 5 秒通过 HTTP 轮询。
- I2C 扫描结果会与设备目录匹配，以推荐正确的设备。
- PORT.13–15 会在板卡、端口卡和检查器中显示共用引脚警告。

`scripts/make-board-assets.py` 会从外壳 STEP 和贴纸 CDR 文件重建 `public/board/`，这些文件不包含在本仓库中。
