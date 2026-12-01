import { createServer } from "node:http";
import { WebSocketServer } from "ws";

const nowMs = Date.now();
const rgb565 = (r, g, b) => ((Math.max(0, Math.min(255, r)) >> 3) << 11) | ((Math.max(0, Math.min(255, g)) >> 2) << 5) | (Math.max(0, Math.min(255, b)) >> 3);
const monoPattern = Array.from({ length: 64 }, (_, index) => {
  const row = Math.floor(index / 8);
  const column = index % 8;
  return row === 0 || row === 7 || column === 0 || column === 7 || row === column ? 1 : 0;
});
const rgbPattern = Array.from({ length: 64 }, (_, index) => {
  const row = Math.floor(index / 8);
  const column = index % 8;
  if ((row + column) % 3 === 0) return rgb565(0, 170, 255);
  if (row < 4) return rgb565(0, 90 + column * 18, 210 - column * 12);
  return rgb565(50 + column * 10, 210 - row * 8, 80 + column * 16);
});
const initial = [
  { mode: "rgb", device: "port.rgb", power: true, settings: { count: 16, order: "grb", brightness: 64, effect: "rainbow", color: "#00aaff", speed: 30 }, metrics: { count: 16, order: "grb", effect: "rainbow", brightness: 64, speed: 30, color: "#00aaff" } },
  { mode: "gpio_out", device: "port.gpio_out", power: true, settings: { level_a: true, level_b: false }, metrics: { level_a: 1, level_b: 0 } },
  { mode: "adc", device: "port.adc", power: true, settings: { auto_read: true, pull: true }, metrics: { raw: 2148, voltage: 1.73, level_b: 1 } },
  { mode: "gpio_in", device: "port.gpio_in", power: true, settings: { auto_read: true, pull: true }, metrics: { level_a: 1, level_b: 0, pull: true } },
  { mode: "i2c", device: "m5.unit.4relay", power: true, settings: { frequency: 100000, auto_read: true }, metrics: { relay: 5, relays: [1, 0, 1, 0], found: [38], addresses: [38], suggest: "m5.unit.4relay" } },
  { mode: "i2c", device: "m5.unit.8encoder", power: true, settings: { frequency: 100000, auto_read: true }, metrics: { count: [12, -3, 48, 0, 7, 19, -1, 256], button: [1, 0, 1, 1, 0, 1, 1, 0], switch: 1, fw: "1.2.3", found: [65], addresses: [65], suggest: "m5.unit.8encoder" } },
  { mode: "pwm", device: "port.pwm", power: true, settings: { pin: "a", freq: 1000, duty: 35 }, metrics: { duty: 35, freq: 1000 } },
  { mode: "chain", device: "port.chain", power: true, settings: { baud: 115200 }, metrics: {
    ready: true,
    now_ms: nowMs,
    devices: [
      { index: 1, type: 1, name: "Chain Encoder", firmware: 2, brightness: 40, color: "#00aaff", online: true, value: 12, increment: 1, button: 0, direction: 0, events: [
        { ts_ms: nowMs - 2600, key: "single", value: 1, raw: 1 },
        { ts_ms: nowMs - 68000, key: "double", value: 2, raw: 2 },
        { ts_ms: nowMs - 190000, key: "long", value: 3, raw: 3 },
      ] },
      { index: 2, type: 17, name: "Chain DLight", firmware: 2, brightness: 40, color: "#ffcc00", online: true, lux: 183, events: [
        { ts_ms: nowMs - 1500, key: "lux_low", value: 24, raw: 0x18 },
        { ts_ms: nowMs - 730000, key: "restored", value: 180, raw: 0xB4 },
      ] },
      { index: 3, type: 7, name: "Chain Switch", firmware: 2, brightness: 40, color: "#000000", online: true, adc: 4092, percent: 99.9, status: 1, direction: 1, events: [
        { ts_ms: nowMs - 3000, key: "open", value: 1, raw: 2 },
        { ts_ms: nowMs - 120000, key: "closed", value: 0, raw: 1 },
      ] },
      { index: 4, type: 2, name: "Chain Angle", firmware: 2, brightness: 40, color: "#000000", online: true, adc: 2048, percent: 50, direction: 0, events: [] },
      { index: 5, type: 15, name: "Chain ENV", firmware: 2, brightness: 40, color: "#00c7be", online: true, temperature_c: 25.4, humidity: 51.8, pressure_hpa: 1008.2, altitude_m: 31.6, events: [
        { ts_ms: nowMs - 8000, key: "env", value: 1, raw: 0x01 },
        { ts_ms: nowMs - 92000, key: "env", value: 10, raw: 0x0A },
      ] },
      { index: 6, type: 16, name: "Chain IMU", firmware: 2, brightness: 40, color: "#af52de", online: false, ax: 12, ay: -8, az: 998, gx: 0.4, gy: -0.2, gz: 1.1, temperature_c: 28.6, events: [
        { ts_ms: nowMs - 5000, key: "imu", value: 5, raw: 0x05 },
      ] },
      { index: 7, type: 11, name: "Chain Buzzer", firmware: 2, brightness: 30, color: "#ff3b30", online: true, freq: 1000, duty: 50, on: true, events: [] },
      { index: 8, type: 5, name: "Chain ToF", firmware: 2, brightness: 20, color: "#ffffff", online: true, distance_mm: 428, events: [] },
      { index: 9, type: 10, name: "Chain MIC", firmware: 2, brightness: 26, color: "#34c759", online: true, adc: 1240, threshold: 1600, events: [
        { ts_ms: nowMs - 4200, key: "sound_high", value: 71, raw: 0x47 },
        { ts_ms: nowMs - 9400, key: "sound_low", value: 38, raw: 0x26 },
      ] },
      { index: 10, type: 4, name: "Chain Joystick", firmware: 2, online: true, x: 32772, y: 32754, x_map: 3, y_map: -2, button: 0, events: [] },
      { index: 11, type: 13, name: "Chain Mono", firmware: 2, brightness: 3, online: true, display: {
        mode: 0,
        brightness: 3,
        rotation: 0,
        pixels: monoPattern,
        scroll: { text: "M5 CHAIN", dir: 0, mode: 1, interval_ms: 100, color: 1, running: false },
      }, events: [] },
      { index: 12, type: 14, name: "Chain RGB", firmware: 2, brightness: 50, online: true, display: {
        mode: 0,
        brightness: 50,
        rotation: 0,
        pixels: rgbPattern,
        scroll: { text: "M5 CHAIN", dir: 0, mode: 1, interval_ms: 100, color: rgb565(8, 122, 193), running: false },
      }, events: [] },
    ],
  } },
  { mode: "off", device: "", power: false, settings: {}, metrics: {} },
  { mode: "off", device: "", power: false, settings: {}, metrics: {} },
  { mode: "i2c", device: "m5.unit.8angle", power: true, settings: { frequency: 100000, auto_read: true }, metrics: { angle: [0, 45, 90, 135, 180, 225, 270, 315], switch: [0, 1, 0, 1, 0, 1, 0, 1], fw: "1.1.0", found: [67], addresses: [67], suggest: "m5.unit.8angle" } },
  { mode: "i2c", device: "m5.unit.pahub", power: true, settings: { frequency: 100000, auto_read: true }, metrics: { channel: 2, found: [112], addresses: [112], suggest: "m5.unit.pahub" } },
  { mode: "off", device: "", power: false, settings: {}, metrics: {} },
  { mode: "i2c", device: "port.i2c", power: true, settings: { frequency: 100000, fast_i2c: false }, metrics: { found: [68, 119], addresses: [68, 119] } },
  { mode: "i2c", device: "m5.unit.ads1115", power: true, settings: { frequency: 100000, auto_read: true }, metrics: { raw: 6612, voltage: 1.652, channel: 1, gain: 1, found: [72], addresses: [72], suggest: "m5.unit.ads1115" } },
  { mode: "i2c", device: "m5.unit.bm8563", power: true, settings: { frequency: 100000, auto_read: true }, metrics: { time: "2026-12-01 17:50:00", found: [81], addresses: [81], suggest: "m5.unit.bm8563" } },
];
const pins = [[20,12],[23,15],[16,8],[49,6],[17,9],[22,14],[50,7],[21,13],[19,11],[18,10],[4,5],[34,39],[37,38],[0,1],[26,27],[3,2]];
const ports = initial.map((item, id) => ({ id, power: item.power, mode: item.mode, device: item.device, settings: item.settings }));
const runtime = initial.map((item, id) => ({
  id, mode: item.mode, device: item.device, power: item.power, auto_read: item.settings?.auto_read ?? true,
  error: "", warnings: id === 12 ? ["UART0 ROM 日志可能与 Chain 帧混叠"] : [],
  metrics: item.metrics, pin_a: pins[id][0], pin_b: pins[id][1],
}));

function defaultChainParams(type) {
  if (type === 7) {
    return [
      { key: "mode", label: "工作模式", unit: "", options: "自锁|点动|切换", min: 0, max: 2, value: 0 },
      { key: "debounce_ms", label: "消抖时间", unit: "ms", options: "", min: 0, max: 200, value: 20 },
      { key: "event_bits", label: "上报事件", unit: "", options: "bits:打开|关闭|长按", min: 0, max: 7, value: 3 },
    ];
  }
  if (type === 1) {
    return [
      { key: "report_mode", label: "上报模式", unit: "", options: "事件|连续|静默", min: 0, max: 2, value: 0 },
      { key: "debounce_ms", label: "消抖时间", unit: "ms", options: "", min: 0, max: 200, value: 10 },
      { key: "step", label: "步进值", unit: "", options: "", min: 1, max: 100, value: 1 },
      { key: "accel_bits", label: "加速事件", unit: "", options: "bits:顺时针|逆时针|按键", min: 0, max: 7, value: 5 },
    ];
  }
  if (type === 10) {
    return [
      { key: "gain", label: "增益", unit: "", options: "1|2|4|8", min: 0, max: 3, value: 1 },
      { key: "threshold_db", label: "触发阈值", unit: "dB", options: "", min: -90, max: 0, value: -40 },
      { key: "event_bits", label: "上报事件", unit: "", options: "bits:超过阈值|恢复正常", min: 0, max: 3, value: 3 },
    ];
  }
  if (type === 17) {
    return [
      { key: "interval_ms", label: "采样周期", unit: "ms", options: "", min: 100, max: 60000, value: 1000 },
      { key: "lux_threshold", label: "光照阈值", unit: "lx", options: "", min: 0, max: 100000, value: 200 },
      { key: "event_bits", label: "上报事件", unit: "", options: "bits:低于阈值|高于阈值", min: 0, max: 3, value: 3 },
    ];
  }
  return [];
}

const chainParams = new Map(
  (runtime[7].metrics.devices || []).map((device) => [Number(device.index), defaultChainParams(Number(device.type))]),
);

let password = "12345678";
let token = "";
let apiToken = "hub_mock_0123456789abcdef01234567";
let openPortApi = false;
let apEnabled = true;
let apSsid = "";
let apPassword = "";
let apChannel = 6;
let staEnabled = false;
let staSsid = "";
let staPassword = "";

const catalog = [
  { id: "port.gpio_in", name: "数字输入", mode: "gpio_in", bus: "gpio", category: "port", support: "driver", settings: [{ key: "auto_read", label: "自动读取", type: "bool", default: true }, { key: "pull", label: "上拉", type: "bool", default: true }] },
  { id: "port.gpio_out", name: "数字输出", mode: "gpio_out", bus: "gpio", category: "port", support: "driver", settings: [{ key: "level_a", label: "A 脚电平", type: "bool", default: false }, { key: "level_b", label: "B 脚电平", type: "bool", default: false }] },
  { id: "port.adc", name: "ADC", mode: "adc", bus: "adc", category: "port", support: "driver", settings: [{ key: "auto_read", label: "自动读取", type: "bool", default: true }, { key: "pull", label: "B 脚上拉", type: "bool", default: true }] },
  { id: "port.pwm", name: "PWM", mode: "pwm", bus: "pwm", category: "port", support: "driver", settings: [{ key: "pin", label: "使用引脚", type: "enum", options: "a,b" }, { key: "freq", label: "频率", type: "number", min: 1, max: 40000, default: 1000, unit: "Hz" }, { key: "duty", label: "占空比", type: "number", min: 0, max: 100, default: 0, unit: "%" }] },
  { id: "port.servo", name: "舵机", mode: "servo", bus: "pwm", category: "port", support: "driver", settings: [{ key: "pin", label: "使用引脚", type: "enum", options: "a,b" }, { key: "angle", label: "角度", type: "number", min: 0, max: 180, default: 90, unit: "°" }] },
  { id: "port.i2c", name: "通用 I2C 总线", mode: "i2c", bus: "i2c", category: "port", support: "driver", settings: [{ key: "frequency", label: "时钟", type: "number", min: 10000, max: 400000, default: 100000, unit: "Hz" }, { key: "fast_i2c", label: "硬件 I2C", type: "bool", default: false }] },
  { id: "i2c.custom", name: "自定义 I2C 协议", mode: "i2c", bus: "i2c", category: "custom", support: "protocol", settings: [{ key: "frequency", label: "时钟", type: "number", min: 10000, max: 400000, default: 100000, unit: "Hz" }] },
  { id: "port.uart", name: "通用 UART 串口", mode: "uart", bus: "uart", category: "port", support: "driver", settings: [{ key: "baud", label: "波特率", type: "number", min: 1200, max: 921600, default: 115200, unit: "bps" }] },
  { id: "uart.custom", name: "自定义 UART 协议", mode: "uart", bus: "uart", category: "custom", support: "protocol", settings: [{ key: "baud", label: "波特率", type: "number", min: 1200, max: 921600, default: 115200, unit: "bps" }] },
  { id: "port.rgb", name: "RGB 灯带", mode: "rgb", bus: "rgb", category: "lighting", support: "driver", settings: [
    { key: "count", label: "灯珠数量", type: "number", min: 1, max: 512, default: 8, unit: "颗" },
    { key: "order", label: "颜色顺序", type: "enum", options: "grb,rgb,grbw,rgbw" },
    { key: "brightness", label: "亮度", type: "number", min: 0, max: 255, default: 64 },
    { key: "effect", label: "效果", type: "enum", options: "solid,rainbow,breath,chase,blink,gradient" },
    { key: "color", label: "颜色", type: "color", default: "#00aaff" },
    { key: "speed", label: "速度", type: "number", min: 1, max: 100, default: 30 },
  ] },
  { id: "port.chain", name: "M5 Chain", mode: "chain", bus: "chain", category: "chain", support: "driver", settings: [{ key: "baud", label: "波特率", type: "number", min: 9600, max: 921600, default: 115200, unit: "bps" }] },
  { id: "m5.unit.env3", name: "Unit ENV III", mode: "i2c", bus: "i2c", category: "sensor", support: "driver", addresses: [68], chip: "SHT30 + BMP280", settings: [] },
  { id: "m5.unit.sht30", name: "Unit SHT30", mode: "i2c", bus: "i2c", category: "sensor", support: "driver", addresses: [68], chip: "SHT30 · 温湿度", settings: [] },
  { id: "m5.unit.bme280", name: "Unit ENV Pro", mode: "i2c", bus: "i2c", category: "sensor", support: "driver", addresses: [119], chip: "BME280 · 温湿压", settings: [] },
  { id: "m5.unit.bh1750", name: "Unit DLight BH1750", mode: "i2c", bus: "i2c", category: "sensor", support: "driver", addresses: [35, 92], settings: [] },
  { id: "m5.unit.4relay", name: "Unit 4Relay", mode: "i2c", bus: "i2c", category: "output", support: "driver", addresses: [38], settings: [{ key: "relay", label: "继电器位", type: "number", min: 0, max: 15, default: 0 }] },
  { id: "m5.unit.8encoder", name: "Unit 8Encoder", mode: "i2c", bus: "i2c", category: "input", support: "driver", addresses: [65], chip: "STM32 · 0x41", settings: [] },
  { id: "m5.unit.8angle", name: "Unit 8Angle", mode: "i2c", bus: "i2c", category: "input", support: "driver", addresses: [67], chip: "STM32 · 0x43", settings: [] },
  { id: "m5.unit.pahub", name: "Unit PaHub", mode: "i2c", bus: "i2c", category: "hub", support: "driver", addresses: [112], chip: "TCA9548A · 0x70", settings: [] },
  { id: "m5.unit.ads1115", name: "Unit ADC", mode: "i2c", bus: "i2c", category: "sensor", support: "driver", addresses: [72], chip: "ADS1115 · 0x48", settings: [] },
  { id: "m5.unit.bm8563", name: "Unit RTC", mode: "i2c", bus: "i2c", category: "sensor", support: "driver", addresses: [81], chip: "BM8563 · 0x51", settings: [] },
];

function ok(body) { return JSON.stringify({ ok: true, ...body }); }
function readBody(req) {
  return new Promise((resolve) => {
    const chunks = [];
    req.on("data", (chunk) => chunks.push(chunk));
    req.on("end", () => resolve(Buffer.concat(chunks).toString("utf8")));
  });
}

function networkStatus() {
  return {
    mac: "60:55:f9:00:00:01",
    hostname: "stamp4x-hub-0001",
    mdns: "stamp4x-hub-0001.local",
    primary_url: "http://127.0.0.1:8780",
    coprocessor: "esp32c6",
    wifi_error: "",
    transports: [
      { name: "ethernet", link: true, ip: "192.168.0.50" },
      { name: "wifi_sta", enabled: staEnabled, connected: staEnabled && Boolean(staSsid), ssid: staSsid, ip: staEnabled && staSsid ? "192.168.0.88" : "0.0.0.0" },
      { name: "wifi_ap", enabled: apEnabled, started: apEnabled, ssid: apSsid || "M5-P4X-Hub-0001", default_ssid: "M5-P4X-Hub-0001", secure: apPassword.length >= 8, channel: apChannel, ip: apEnabled ? "192.168.4.1" : "0.0.0.0" },
    ],
  };
}

function publicConfig() {
  return {
    schema: 1,
    name: "Mock Hub",
    password_set: Boolean(password),
    api_token_set: true,
    open_port_api: openPortApi,
    ap_enabled: apEnabled,
    ap_ssid: apSsid,
    ap_password_set: Boolean(apPassword),
    ap_channel: apChannel,
    sta_enabled: staEnabled,
    sta_ssid: staSsid,
    sta_password_set: Boolean(staPassword),
    ports,
  };
}

const server = createServer(async (req, res) => {
  const url = new URL(req.url, "http://127.0.0.1");
  res.setHeader("Access-Control-Allow-Origin", "*");
  res.setHeader("Access-Control-Allow-Headers", "Content-Type, Authorization, X-API-Key");
  res.setHeader("Access-Control-Allow-Methods", "GET, PUT, POST, OPTIONS");
  if (req.method === "OPTIONS") { res.writeHead(204); res.end(); return; }

  const rawAuth = req.headers.authorization || req.headers["x-api-key"] || url.searchParams.get("token") || "";
  const tok = String(rawAuth).replace(/^Bearer\s+/i, "");
  const isPublic = ["/api/v1/info", "/api/v1/auth/login", "/api/v1/network", "/api/v1/devices/catalog"].includes(url.pathname) && req.method === "GET";
  const isPortApi = url.pathname === "/api/v1/state" || url.pathname === "/api/v1/ports" || url.pathname.startsWith("/api/v1/ports/");
  const authorized = isPublic || url.pathname === "/api/v1/auth/login" || (openPortApi && isPortApi) || (tok && (tok === token || tok === apiToken));

  if (!authorized) {
    res.writeHead(401, { "Content-Type": "application/json" });
    res.end(JSON.stringify({ ok: false, error: "需要登录" }));
    return;
  }

  const body = req.method === "GET" ? {} : JSON.parse((await readBody(req)) || "{}");
  let payload = ok({});

  if (url.pathname === "/api/v1/info") {
    payload = ok({
      product: "M5StamP4X Hub", sku: "C163", firmware: "0.2.0-mock", built: "mock", idf: "v6.1",
      chip_revision: 302, uptime_s: 123, heap_free: 400000, psram_free: 33000000, health: "模拟设备",
      ioe_version: 0x57, pmic_hw: 0x05, pmic_fw: 0x54, password_default: password === "12345678",
      open_port_api: openPortApi,
      network: networkStatus(),
    });
  } else if (url.pathname === "/api/v1/state" || url.pathname === "/api/v1/ports") {
    payload = ok({ ports: runtime, config: publicConfig() });
  } else if (url.pathname === "/api/v1/devices/catalog") {
    payload = ok({ devices: catalog });
  } else if (url.pathname === "/api/v1/power") {
    payload = ok({ ready: true, bus_mv: 4980, current_ua: 120000, shunt_uv: 600, power_uw: 597600 });
  } else if (url.pathname === "/api/v1/auth/login") {
    if (password && body.password !== password) { res.writeHead(401); res.end(JSON.stringify({ ok: false, error: "密码不正确" })); return; }
    token = "mock-token";
    payload = ok({ token });
  } else if (url.pathname === "/api/v1/auth/token") {
    if (req.method === "POST") {
      if (body.rotate !== false) apiToken = `hub_mock_${Math.random().toString(16).slice(2, 18)}`;
      if (body.open_port_api !== undefined) openPortApi = Boolean(body.open_port_api);
    }
    payload = ok({ api_token: apiToken, open_port_api: openPortApi });
  } else if (url.pathname === "/api/v1/network/scan") {
    payload = ok({
      networks: [
        { ssid: "M5Stack-Office", rssi: -45, channel: 6, secure: true },
        { ssid: "Lab-2.4G", rssi: -62, channel: 11, secure: true },
        { ssid: "Guest-Open", rssi: -71, channel: 1, secure: false },
      ],
    });
  } else if (url.pathname === "/api/v1/network" && req.method === "PUT") {
    if (body.ap_enabled !== undefined) apEnabled = Boolean(body.ap_enabled);
    if (body.ap_ssid !== undefined) apSsid = String(body.ap_ssid);
    if (body.ap_password !== undefined) apPassword = String(body.ap_password);
    if (body.ap_channel !== undefined) apChannel = Number(body.ap_channel);
    if (body.sta_enabled !== undefined) staEnabled = Boolean(body.sta_enabled);
    if (body.sta_ssid !== undefined) staSsid = String(body.sta_ssid);
    if (body.sta_password !== undefined) staPassword = String(body.sta_password);
    payload = ok({ ...publicConfig(), network: networkStatus() });
  } else if (url.pathname.startsWith("/api/v1/ports/") && url.pathname.endsWith("/action")) {
    const id = Number(url.pathname.split("/")[4]);
    const p = runtime[id];
    if (body.action === "write" && p.mode === "gpio_out") {
      if (body.pin === "a") p.metrics.level_a = body.level ? 1 : 0;
      else if (body.pin === "b") p.metrics.level_b = body.level ? 1 : 0;
      else {
        if (body.level_a !== undefined) p.metrics.level_a = body.level_a ? 1 : 0;
        if (body.level_b !== undefined) p.metrics.level_b = body.level_b ? 1 : 0;
      }
      ports[id].settings.level_a = Boolean(p.metrics.level_a);
      ports[id].settings.level_b = Boolean(p.metrics.level_b);
      payload = ok({ ...p.metrics });
    } else if (body.action === "scan") {
      p.metrics.addresses = [0x44, 0x77];
      p.metrics.found = [0x44, 0x77];
      payload = ok({
        addresses: [{ address: 0x44, system: false }, { address: 0x77, system: false }],
        diagnostic: `mock scan ${"0123456789abcdef".repeat(12)}`,
        scan_detail: Array.from({ length: 32 }, (_, address) => ({
          address: address + 0x10,
          state: address === 0x34 || address === 0x67 ? "ack" : "nack",
          timing_us: 420 + address,
        })),
      });
    } else if (p.mode === "chain" && body.action === "params") {
      payload = ok({ params: chainParams.get(Number(body.index)) || [] });
    } else if (p.mode === "chain" && body.action === "param") {
      const list = chainParams.get(Number(body.index)) || [];
      const param = list.find((item) => item.key === body.key);
      if (param) param.value = body.value;
      payload = ok({ params: list });
    } else if (p.mode === "chain" && Array.isArray(p.metrics.devices)) {
      const device = p.metrics.devices.find((item) => Number(item.index) === Number(body.index));
      if (device) {
        if (body.action === "display") {
          const mono = Number(device.type) === 13;
          if (!device.display || typeof device.display !== "object") {
            device.display = {
              mode: 0,
              brightness: mono ? 3 : 50,
              rotation: 0,
              pixels: Array(64).fill(0),
              scroll: { text: "", dir: 0, mode: 1, interval_ms: 100, color: mono ? 1 : rgb565(8, 122, 193), running: false },
            };
          }
          const display = device.display;
          if (body.op === "buffer" && Array.isArray(body.pixels) && body.pixels.length === 64) {
            display.pixels = body.pixels.map((pixel) => mono ? (Number(pixel) ? 1 : 0) : Math.max(0, Math.min(0xffff, Number(pixel) || 0)));
          } else if (body.op === "pixel") {
            const x = Math.max(0, Math.min(7, Math.round(Number(body.x) || 0)));
            const y = Math.max(0, Math.min(7, Math.round(Number(body.y) || 0)));
            display.pixels[y * 8 + x] = mono ? (Number(body.color) ? 1 : 0) : Math.max(0, Math.min(0xffff, Number(body.color) || 0));
          } else if (body.op === "clear") {
            display.pixels = Array(64).fill(0);
          } else if (body.op === "scroll") {
            display.scroll = {
              ...display.scroll,
              text: String(body.text || "").slice(0, 32),
              dir: Math.max(0, Math.min(3, Math.round(Number(body.dir) || 0))),
              mode: Math.max(0, Math.min(2, Math.round(Number(body.mode) || 0))),
              interval_ms: Math.max(0, Math.min(65535, Math.round(Number(body.interval_ms) || 0))),
              color: mono ? 1 : Math.max(0, Math.min(0xffff, Number(body.color) || 0)),
            };
          } else if (body.op === "scroll_state") {
            display.scroll.running = Boolean(body.running);
          } else if (body.op === "mode") {
            display.mode = Number(body.value) ? 1 : 0;
          } else if (body.op === "brightness") {
            display.brightness = Math.max(0, Math.min(mono ? 7 : 100, Math.round(Number(body.value) || 0)));
          } else if (body.op === "rotation") {
            display.rotation = Math.max(0, Math.min(3, Math.round(Number(body.value) || 0)));
          }
          payload = ok({ display });
        } else if (body.action === "rgb" && typeof body.color === "string") device.color = body.color;
        else if (body.action === "brightness") device.brightness = Number(body.value);
        else if (body.action === "direction") device.direction = Number(body.value) ? 1 : 0;
        else if (body.action === "reset") device.value = 0;
        else if (body.action === "buzzer") {
          device.on = Boolean(body.on);
          device.freq = Number(body.freq);
          device.duty = Number(body.duty);
        }
      }
      if (body.action !== "display") payload = ok({ action: body.action, index: body.index });
    } else if (p.mode === "i2c" && p.device === "m5.unit.4relay") {
      let mask = Number(p.metrics.relay) || 0;
      if (body.action === "toggle") mask ^= 1 << (Number(body.channel) & 3);
      else if (body.action === "set") {
        const bit = 1 << (Number(body.channel) & 3);
        mask = body.on ? mask | bit : mask & ~bit;
      } else if (body.action === "relay") mask = Number(body.relay) & 15;
      p.metrics.relay = mask;
      p.metrics.relays = [0, 1, 2, 3].map((channel) => (mask >> channel) & 1);
      payload = ok({ ...p.metrics });
    } else if (p.mode === "i2c" && p.device === "m5.unit.8encoder") {
      if (body.action === "reset") {
        const index = Math.max(0, Math.min(7, Number(body.index) || 0));
        p.metrics.count[index] = 0;
      } else if (body.action === "reset_all") {
        p.metrics.count = Array.from({ length: 8 }, () => 0);
      }
      payload = ok({ ...p.metrics, action: body.action });
    } else if (p.mode === "i2c" && p.device === "m5.unit.8angle") {
      payload = ok({ ...p.metrics, action: body.action });
    } else if (p.mode === "i2c" && p.device === "m5.unit.pahub") {
      if (body.action === "channel") p.metrics.channel = Math.max(0, Math.min(5, Number(body.channel) || 0));
      payload = ok({ ...p.metrics });
    } else if (p.mode === "i2c" && p.device === "m5.unit.ads1115") {
      if (body.action === "read") {
        const channel = Math.max(0, Math.min(3, Number(body.channel) || 0));
        const gain = Number(body.gain) || 1;
        const raw = 6400 + channel * 731;
        p.metrics = { ...p.metrics, raw, voltage: raw * 0.0001875 / gain, channel, gain };
      }
      payload = ok({ ...p.metrics, action: body.action });
    } else if (p.mode === "i2c" && p.device === "m5.unit.bm8563") {
      if (body.action === "sync") {
        p.metrics.time = new Date(Number(body.epoch) * 1000).toLocaleString("zh-CN", { hour12: false });
      }
      payload = ok({ ...p.metrics, action: body.action });
    } else {
      payload = ok({ ...p.metrics, action: body.action || "ok" });
    }
  } else if (url.pathname.startsWith("/api/v1/ports/")) {
    const id = Number(url.pathname.split("/")[4]);
    if (req.method === "GET") {
      payload = ok({ port: { ...runtime[id], settings: ports[id].settings } });
    } else {
      Object.assign(ports[id], body);
      const s = ports[id].settings || {};
      let metrics = runtime[id].metrics || {};
      if (ports[id].mode === "gpio_in") metrics = { level_a: 1, level_b: 0, pull: s.pull ?? true };
      else if (ports[id].mode === "gpio_out") metrics = { level_a: s.level_a ? 1 : 0, level_b: s.level_b ? 1 : 0 };
      else if (ports[id].mode === "adc") metrics = { raw: 2048, voltage: 1.65, level_b: 1 };
      else if (ports[id].mode === "rgb") metrics = { count: s.count ?? 8, order: s.order ?? "grb", brightness: s.brightness ?? 64, effect: s.effect ?? "solid", color: s.color ?? "#00aaff", speed: s.speed ?? 30 };
      else if (ports[id].mode === "pwm") metrics = { freq: s.freq ?? 1000, duty: s.duty ?? 0 };
      else if (ports[id].mode === "servo") metrics = { freq: 50, angle: s.angle ?? 90 };
      else if (ports[id].mode === "off") metrics = {};
      Object.assign(runtime[id], { mode: ports[id].mode, device: ports[id].device, power: ports[id].power, auto_read: s.auto_read ?? true, metrics });
      payload = ok({ ports: runtime, config: publicConfig() });
    }
  } else if (url.pathname === "/api/v1/config/export") {
    payload = ok({ config: publicConfig() });
  } else if (url.pathname === "/api/v1/config/import") {
    payload = ok(publicConfig());
  }

  res.writeHead(200, { "Content-Type": "application/json" });
  res.end(payload);
});

const wss = new WebSocketServer({ server, path: "/ws" });
wss.on("connection", (socket) => {
  socket.send(JSON.stringify({ type: "event", topic: "ports", data: runtime }));
});
server.listen(8780, () => console.log("mock device http://127.0.0.1:8780"));
