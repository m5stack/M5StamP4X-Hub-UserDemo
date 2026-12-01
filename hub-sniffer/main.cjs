const { app, BrowserWindow, ipcMain } = require("electron");
const dgram = require("dgram");
const os = require("os");
const path = require("path");
const multicast = require("multicast-dns");

const devices = new Map();
let win;

function remember(device) {
  if (!device || (!device.ip && !device.mdns)) return;
  const key = device.mac || device.mdns || device.ip;
  devices.set(key, { ...devices.get(key), ...device, seen: Date.now() });
  if (win) win.webContents.send("devices", [...devices.values()]);
}

function startDiscovery() {
  const mdns = multicast();
  mdns.on("response", (response) => {
    const all = [...(response.answers || []), ...(response.additionals || [])];
    const ptr = all.find((item) => item.type === "PTR" && String(item.data).includes("m5hub"));
    const a = all.find((item) => item.type === "A");
    if (ptr && a) {
      remember({ ip: a.data, mdns: a.name || "", name: "M5StamP4X Hub", source: "mdns" });
    }
  });
  setInterval(() => mdns.query({ questions: [{ name: "_m5hub._tcp.local", type: "PTR" }] }), 4000);

  const udp = dgram.createSocket("udp4");
  udp.on("message", (message) => {
    try {
      const json = JSON.parse(message.toString());
      const ethernet = (json.transports || []).find((item) => item.name === "ethernet" && item.ip && item.ip !== "0.0.0.0");
      const ap = (json.transports || []).find((item) => item.name === "wifi_ap" && item.started);
      remember({
        ip: ethernet ? ethernet.ip : ap ? ap.ip : "",
        ap: ap ? ap.ip : "",
        mdns: json.mdns || (json.hostname ? `${json.hostname}.local` : ""),
        mac: json.mac,
        name: json.product || json.hostname || "M5StamP4X Hub",
        source: "udp",
        firmware: json.firmware,
      });
    } catch {
      // Ignore malformed UDP frames.
    }
  });
  udp.bind(3232, () => udp.setBroadcast(true));
  const query = Buffer.from("M5HUB?");
  setInterval(() => udp.send(query, 3232, "255.255.255.255"), 3000);
}

async function scanSubnet() {
  const ips = [];
  for (const entries of Object.values(os.networkInterfaces())) {
    for (const entry of entries || []) {
      if (entry.family !== "IPv4" || entry.internal) continue;
      const parts = entry.address.split(".");
      if (parts.length !== 4) continue;
      const prefix = parts.slice(0, 3).join(".");
      for (let host = 1; host < 255; host++) ips.push(`${prefix}.${host}`);
    }
  }
  let cursor = 0;
  async function worker() {
    while (cursor < ips.length) {
      const ip = ips[cursor++];
      try {
        const response = await fetch(`http://${ip}/api/v1/info`, { signal: AbortSignal.timeout(350) });
        if (!response.ok) continue;
        const json = await response.json();
        if (json.sku === "C163" || json.product === "M5StamP4X Hub") {
          remember({
            ip,
            mdns: json.network && json.network.mdns,
            mac: json.network && json.network.mac,
            firmware: json.firmware,
            name: json.product,
            source: "scan",
          });
        }
      } catch {
        // Host unreachable.
      }
    }
  }
  await Promise.all(Array.from({ length: 32 }, worker));
}

function validHost(host) {
  return typeof host === "string" && /^(?:\d{1,3}(?:\.\d{1,3}){3}|[a-z0-9]([a-z0-9-]*[a-z0-9])?(?:\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)*)$/i.test(host);
}

ipcMain.handle("scan", () => scanSubnet().then(() => [...devices.values()]));
ipcMain.handle("open-device", (_event, host) => {
  if (!validHost(host)) throw new Error("请输入有效的 IP 或域名");
  const origin = `http://${host}`;
  const device = new BrowserWindow({
    width: 1280,
    height: 860,
    webPreferences: { contextIsolation: true, sandbox: true, nodeIntegration: false },
  });
  device.webContents.on("will-navigate", (event, url) => {
    if (new URL(url).origin !== origin) event.preventDefault();
  });
  device.webContents.setWindowOpenHandler(() => ({ action: "deny" }));
  return device.loadURL(origin + "/");
});

app.whenReady().then(() => {
  startDiscovery();
  win = new BrowserWindow({
    width: 1020,
    height: 740,
    webPreferences: { preload: path.join(__dirname, "preload.cjs"), contextIsolation: true, sandbox: true },
  });
  win.loadFile("index.html");
});
