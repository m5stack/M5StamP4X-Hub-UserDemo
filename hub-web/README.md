# StamP4X Hub Web Console

**English** | [中文](README.zh-CN.md)

Preact + Vite console that the firmware serves from the Hub itself.

## Development

```bash
npm install
node mock/server.mjs           # mock Hub on 127.0.0.1:8780
npm run dev -- --host 127.0.0.1
```

Open `http://127.0.0.1:5174`. Vite proxies `/api` and `/ws` to the mock Hub. To work against a real Hub, change the proxy target in `vite.config.ts`.

## Build

```bash
npm run build
```

Output goes to `dist/`. `../hub-firmware/tools/pack_web.py` gzips it and embeds it into the firmware.

## Pages

- **Ports:** 3D board model with 8 port cards on each side. Click a card to open its inspector with settings, live readings and controls.
- **Network:** Ethernet, Wi-Fi AP/STA, mDNS, UDP, USB serial and HTTP status.
- **Power:** INA226 readings, current trend, 5 V switches for all 16 ports.
- **System:** firmware info, config import/export, admin password, API token, OTA, reboot, factory reset.

## Behaviour

- Port state arrives over the WebSocket. If the socket drops, the page reconnects and polls over HTTP every 5 s meanwhile.
- I2C scan results are matched against the device catalog to suggest the right device.
- PORT.13–15 show shared-pin warnings on the board, the cards and the inspector.

`scripts/make-board-assets.py` rebuilds `public/board/` from the enclosure STEP and sticker CDR files, which are not part of this repository.
