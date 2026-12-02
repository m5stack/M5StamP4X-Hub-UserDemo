const { app, BrowserWindow, ipcMain } = require("electron");
const dgram = require("dgram");
const os = require("os");
const path = require("path");
const multicast = require("multicast-dns");

const devices = new Map();
const VIRTUAL_INTERFACE_RE = /^(docker|veth|br-|virbr|vmnet|vbox|vethernet|wsl|tun|tap|utun|zt)/i;
let win;

function isValidIpv4(value) {
  const parts = String(value || "").split(".");
  return parts.length === 4 && parts.every((part) => /^\d{1,3}$/.test(part) && Number(part) <= 255);
}

function cleanIp(value) {
  const ip = String(value || "").trim();
  return isValidIpv4(ip) && ip !== "0.0.0.0" ? ip : "";
}

// Every Hub's own hotspot is 192.168.4.1, so AP addresses never identify a device.
function matchIps(d) {
  return deviceIps(d).filter((ip) => ip !== cleanIp(d.ap) && !ip.startsWith("192.168.4."));
}

function deviceIps(device) {
  return [...new Set([device.eth, device.sta, device.ap, device.answeredIp, device.ip].map(cleanIp).filter(Boolean))];
}

function normalizeDevice(input) {
  if (!input || typeof input !== "object") return null;
  const network = input.network && typeof input.network === "object" ? input.network : {};
  const transports = Array.isArray(network.transports) ? network.transports : (Array.isArray(input.transports) ? input.transports : []);
  const transportIp = (name) => cleanIp(transports.find((entry) => entry && entry.name === name)?.ip);
  const device = {
    name: String(input.name || input.product || "StamP4X Hub"),
    hostname: String(input.hostname || network.hostname || "").trim(),
    mdns: String(input.mdns || network.mdns || "").trim().replace(/\.$/, ""),
    mac: String(input.mac || network.mac || "").trim().toLowerCase(),
    eth: cleanIp(input.eth) || transportIp("ethernet"),
    sta: cleanIp(input.sta) || transportIp("wifi_sta"),
    ap: cleanIp(input.ap) || transportIp("wifi_ap"),
    answeredIp: cleanIp(input.answeredIp) || cleanIp(input.ip),
    firmware: String(input.firmware || "").trim(),
    source: String(input.source || ""),
    seen: Number(input.seen) || Date.now(),
  };
  return device.mdns || device.hostname || deviceIps(device).length ? device : null;
}

function mergeDevice(base, update) {
  const merged = { ...base };
  for (const [key, value] of Object.entries(update)) {
    if (value !== undefined && value !== null && value !== "") merged[key] = value;
  }
  return merged;
}

function sameText(a, b) {
  return Boolean(a && b && String(a).replace(/\.$/, "").toLowerCase() === String(b).replace(/\.$/, "").toLowerCase());
}

function sameMac(a, b) {
  return Boolean(a && b && String(a).toLowerCase() === String(b).toLowerCase());
}

function remember(input) {
  const device = normalizeDevice(input);
  if (!device) return;
  const nextIps = matchIps(device);
  const matches = [];
  for (const [key, item] of devices) {
    const sharesIp = nextIps.some((ip) => matchIps(item).includes(ip));
    if (sameMac(device.mac, item.mac) || sameText(device.mdns, item.mdns) || sharesIp) matches.push(key);
  }
  let merged = {};
  for (const key of matches) merged = mergeDevice(merged, devices.get(key));
  merged = mergeDevice(merged, device);
  merged.seen = Date.now();
  for (const key of matches) devices.delete(key);
  const key = merged.mac
    ? `mac:${merged.mac}`
    : merged.mdns
      ? `mdns:${merged.mdns}`
      : merged.hostname
        ? `host:${merged.hostname}`
        : `ip:${deviceIps(merged)[0]}`;
  devices.set(key, merged);
  if (win) win.webContents.send("devices", [...devices.values()]);
}

function deviceFromInfo(json, answeredIp, source) {
  const network = json.network && typeof json.network === "object" ? json.network : {};
  const transports = Array.isArray(network.transports)
    ? network.transports
    : (Array.isArray(json.transports) ? json.transports : []);
  const ipFor = (name) => cleanIp(transports.find((item) => item && item.name === name)?.ip);
  return normalizeDevice({
    name: json.product || "StamP4X Hub",
    hostname: network.hostname || json.hostname || "",
    mdns: network.mdns || json.mdns || "",
    mac: network.mac || json.mac || "",
    eth: ipFor("ethernet"),
    sta: ipFor("wifi_sta"),
    ap: ipFor("wifi_ap"),
    answeredIp: cleanIp(answeredIp),
    firmware: json.firmware || "",
    source,
  });
}

function startDiscovery() {
  const mdns = multicast();
  mdns.on("response", (response) => {
    const all = [...(response.answers || []), ...(response.additionals || [])];
    const ptr = all.find((item) => item.type === "PTR" && String(item.data).includes("m5hub"));
    const a = all.find((item) => item.type === "A");
    if (ptr && a) {
      remember({
        answeredIp: a.data,
        mdns: a.name || "",
        name: "StamP4X Hub",
        source: "mdns",
      });
    }
  });
  setInterval(() => mdns.query({ questions: [{ name: "_m5hub._tcp.local", type: "PTR" }] }), 4000);

  const udp = dgram.createSocket("udp4");
  udp.on("message", (message, rinfo) => {
    try {
      const json = JSON.parse(message.toString());
      const device = deviceFromInfo(json, rinfo && rinfo.address, "udp");
      if (device) remember(device);
    } catch {
      // Ignore malformed UDP frames.
    }
  });
  udp.bind(3232, () => udp.setBroadcast(true));
  const query = Buffer.from("M5HUB?");
  setInterval(() => udp.send(query, 3232, "255.255.255.255"), 3000);
}

async function scanSubnet() {
  const ips = new Set();
  for (const [name, entries] of Object.entries(os.networkInterfaces())) {
    if (VIRTUAL_INTERFACE_RE.test(name)) continue;
    for (const entry of entries || []) {
      if (entry.family !== "IPv4" || entry.internal) continue;
      if (String(entry.address).startsWith("169.254.")) continue;
      const parts = String(entry.address).split(".");
      if (parts.length !== 4) continue;
      const prefix = parts.slice(0, 3).join(".");
      for (let host = 1; host < 255; host += 1) ips.add(`${prefix}.${host}`);
    }
  }

  const hosts = [...ips];
  let cursor = 0;
  async function worker() {
    while (cursor < hosts.length) {
      const ip = hosts[cursor++];
      try {
        const response = await fetch(`http://${ip}/api/v1/info`, { signal: AbortSignal.timeout(350) });
        if (!response.ok) continue;
        const json = await response.json();
        if (json.sku === "C163" || json.product === "M5StamP4X Hub") {
          remember(deviceFromInfo(json, ip, "scan"));
        }
      } catch {
        // Host unreachable.
      }
    }
  }
  await Promise.all(Array.from({ length: 32 }, worker));
}

function validHost(host) {
  const value = String(host || "").trim();
  if (!value || value.length > 253) return false;
  if (/^\d+(?:\.\d+){3}$/.test(value)) return isValidIpv4(value);
  return /^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]*[a-z0-9])?)*$/i.test(value);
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
  return device.loadURL(`${origin}/`);
});

app.whenReady().then(() => {
  startDiscovery();
  win = new BrowserWindow({
    width: 1020,
    height: 740,
    webPreferences: { preload: path.join(__dirname, "preload.cjs"), contextIsolation: true, sandbox: true },
  });
  win.loadFile(path.join(__dirname, "index.html"));
});
