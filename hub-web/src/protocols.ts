import type { CustomProtocol, PortConfig, PortState } from "./api";
import { tr } from "./i18n";

export interface HttpEndpointDoc {
  id: string;
  title: string;
  method: "GET" | "PUT" | "POST";
  path: string;
  body?: Record<string, unknown>;
  responseHint: string;
}

export const BUILTIN_I2C_TEMPLATES: Record<string, CustomProtocol> = {
  "m5.unit.env3": {
    name: "Unit ENV III · SHT30",
    bus: "i2c",
    address: "0x44",
    init_cmds: [],
    poll: { write_hex: "24 00", wait_ms: 20, read_len: 6 },
    fields: [
      { key: "temperature_c", label: "温度", unit: "°C", offset: 0, type: "u16be", scale: 0.00267033, add: -45, decimals: 2 },
      { key: "humidity", label: "湿度", unit: "%", offset: 3, type: "u16be", scale: 0.0015259, add: 0, decimals: 1 },
    ],
    actions: [
      { name: "soft_reset", label: "软复位", write_hex: "30 A2", param_type: "none", description: "发送 SHT30 软复位指令" },
    ],
  },
  "m5.unit.sht30": {
    name: "Unit ENV II · SHT30",
    bus: "i2c",
    address: "0x44",
    init_cmds: [],
    poll: { write_hex: "24 00", wait_ms: 20, read_len: 6 },
    fields: [
      { key: "temperature_c", label: "温度", unit: "°C", offset: 0, type: "u16be", scale: 0.00267033, add: -45, decimals: 2 },
      { key: "humidity", label: "湿度", unit: "%", offset: 3, type: "u16be", scale: 0.0015259, add: 0, decimals: 1 },
    ],
    actions: [],
  },
  "m5.unit.sht4x": {
    name: "Unit ENV IV · SHT40",
    bus: "i2c",
    address: "0x44",
    init_cmds: [],
    poll: { write_hex: "FD", wait_ms: 10, read_len: 6 },
    fields: [
      { key: "temperature_c", label: "温度", unit: "°C", offset: 0, type: "u16be", scale: 0.00267033, add: -45, decimals: 2 },
      { key: "humidity", label: "湿度", unit: "%", offset: 3, type: "u16be", scale: 0.00190738, add: -6, decimals: 1 },
    ],
    actions: [],
  },
  "m5.unit.aht20": {
    name: "AHT20 温湿度模块",
    bus: "i2c",
    address: "0x38",
    init_cmds: [{ write_hex: "BE 08 00", wait_ms: 10 }],
    poll: { write_hex: "AC 33 00", wait_ms: 80, read_len: 6 },
    fields: [
      { key: "humidity", label: "湿度", unit: "%", offset: 1, type: "u24be", shift: 4, scale: 0.0000953674, add: 0, decimals: 1 },
      { key: "temperature_c", label: "温度", unit: "°C", offset: 3, type: "u24be", mask: "0x0FFFFF", scale: 0.0001907349, add: -50, decimals: 2 },
    ],
    actions: [],
  },
  "m5.unit.bh1750": {
    name: "Unit DLight · BH1750",
    bus: "i2c",
    address: "0x23",
    init_cmds: [
      { write_hex: "01", wait_ms: 5 },
      { write_hex: "10", wait_ms: 20 },
    ],
    poll: { write_hex: "", wait_ms: 0, read_len: 2 },
    fields: [
      { key: "lux", label: "光照", unit: "lx", offset: 0, type: "u16be", scale: 0.833333, add: 0, decimals: 1 },
    ],
    actions: [],
  },
  "m5.unit.sgp30": {
    name: "Unit TVOC · SGP30",
    bus: "i2c",
    address: "0x58",
    init_cmds: [{ write_hex: "20 03", wait_ms: 10 }],
    poll: { write_hex: "20 08", wait_ms: 15, read_len: 6 },
    fields: [
      { key: "eco2_ppm", label: "eCO2", unit: "ppm", offset: 0, type: "u16be", scale: 1, add: 0, decimals: 0 },
      { key: "tvoc_ppb", label: "TVOC", unit: "ppb", offset: 3, type: "u16be", scale: 1, add: 0, decimals: 0 },
    ],
    actions: [],
  },
  "m5.unit.scd40": {
    name: "Unit CO2 · SCD40",
    bus: "i2c",
    address: "0x62",
    init_cmds: [{ write_hex: "21 B1", wait_ms: 10 }],
    poll: { write_hex: "EC 05", wait_ms: 5, read_len: 9 },
    fields: [
      { key: "co2_ppm", label: "CO2", unit: "ppm", offset: 0, type: "u16be", scale: 1, add: 0, decimals: 0 },
      { key: "temperature_c", label: "温度", unit: "°C", offset: 3, type: "u16be", scale: 0.00267033, add: -45, decimals: 2 },
      { key: "humidity", label: "湿度", unit: "%", offset: 6, type: "u16be", scale: 0.0015259, add: 0, decimals: 1 },
    ],
    actions: [],
  },
  "m5.unit.4relay": {
    name: "Unit 4Relay",
    bus: "i2c",
    address: "0x26",
    init_cmds: [{ write_hex: "10 01", wait_ms: 5 }],
    poll: { write_hex: "11", wait_ms: 0, read_len: 1 },
    fields: [
      { key: "relay", label: "继电器位", unit: "", offset: 0, type: "u8", scale: 1, add: 0, decimals: 0 },
    ],
    actions: [
      { name: "relay", label: "设置继电器掩码 (0–15)", write_hex: "11 {value:u8}", param_key: "value", param_type: "number", param_default: 1, param_min: 0, param_max: 15 },
      { name: "all_off", label: "全部断开", write_hex: "11 00", param_type: "none" },
      { name: "all_on", label: "全部吸合", write_hex: "11 0F", param_type: "none" },
    ],
  },
};

export function defaultI2cProtocol(detectedAddr?: number): CustomProtocol {
  const addrHex = detectedAddr ? `0x${detectedAddr.toString(16).toUpperCase().padStart(2, "0")}` : "0x44";
  return {
    name: tr("自定义 I2C 设备", "Custom I2C Device"),
    bus: "i2c",
    address: addrHex,
    init_cmds: [],
    poll: { write_hex: "00", wait_ms: 10, read_len: 2 },
    fields: [
      { key: "value", label: tr("读数", "Value"), unit: "", offset: 0, type: "u16be", scale: 1, add: 0, decimals: 2 },
    ],
    actions: [
      { name: "write_reg", label: tr("写寄存器", "Write register"), write_hex: "00 {value:u8}", param_key: "value", param_type: "number", param_default: 1 },
    ],
  };
}

export function defaultUartProtocol(): CustomProtocol {
  return {
    name: tr("自定义 UART 设备", "Custom UART Device"),
    bus: "uart",
    init_cmds: [],
    poll: { write_hex: "", tx_text: "", append_crc: "none", wait_ms: 50, read_len: 16 },
    fields: [
      { key: "data", label: tr("解析数据", "Parsed"), unit: "", offset: 0, type: "ascii", decimals: 0 },
    ],
    actions: [
      { name: "send_cmd", label: tr("发送指令", "Send command"), tx_text: "{text}\\r\\n", param_key: "text", param_type: "text", param_default: "AT" },
    ],
  };
}

export function cloneProtocolForDevice(deviceId: string, detectedAddr?: number): CustomProtocol {
  const tpl = BUILTIN_I2C_TEMPLATES[deviceId];
  if (tpl) return JSON.parse(JSON.stringify(tpl)) as CustomProtocol;
  if (deviceId.startsWith("uart")) return defaultUartProtocol();
  return defaultI2cProtocol(detectedAddr);
}

export function buildHttpProtocolDocs(
  portId: number,
  config?: PortConfig,
  runtime?: PortState,
): HttpEndpointDoc[] {
  const mode = config?.mode || runtime?.mode || "off";
  const device = config?.device || runtime?.device || "";
  const settings = config?.settings || {};
  const proto = (settings.protocol && typeof settings.protocol === "object")
    ? (settings.protocol as CustomProtocol)
    : undefined;

  const docs: HttpEndpointDoc[] = [];
  const basePath = `/api/v1/ports/${portId}`;
  const actionPath = `/api/v1/ports/${portId}/action`;

  // 1. Always include single-port GET
  let metricSummary = "power, mode, metrics";
  if (mode === "gpio_in") metricSummary = "metrics: { level_a: 0|1, level_b: 0|1, pull: bool }";
  else if (mode === "gpio_out") metricSummary = "metrics: { level_a: 0|1, level_b: 0|1 }";
  else if (mode === "adc") metricSummary = "metrics: { voltage: V, raw: 0..4095, level_b: 0|1 }";
  else if (mode === "pwm") metricSummary = "metrics: { freq: Hz, duty: 0..100 }";
  else if (mode === "servo") metricSummary = "metrics: { freq: 50, angle: 0..180 }";
  else if (mode === "rgb") metricSummary = "metrics: { count, effect, brightness, speed, color, order }";
  else if (proto?.fields?.length) {
    metricSummary = `metrics: { ${proto.fields.map((f) => `${f.key}${f.unit ? `(${f.unit})` : ""}`).join(", ")} }`;
  } else if (mode === "i2c") {
    metricSummary = "metrics: { addresses / temperature_c / humidity / ... }";
  } else if (mode === "uart") {
    metricSummary = "metrics: { rx: hex, baud, ready }";
  } else if (mode === "chain") {
    metricSummary = "metrics: { devices: [...] }";
  }

  docs.push({
    id: "get_port",
    title: tr("查询该口实时状态与读数", "Read port state & metrics"),
    method: "GET",
    path: basePath,
    responseHint: metricSummary,
  });

  if (mode === "gpio_in") {
    docs.push({
      id: "gpio_read",
      title: tr("主动触发一次双脚读取", "Trigger immediate dual-pin read"),
      method: "POST",
      path: actionPath,
      body: { action: "read" },
      responseHint: "{ ok: true, level_a: 0|1, level_b: 0|1 }",
    });
  } else if (mode === "gpio_out") {
    docs.push(
      {
        id: "gpio_write_a",
        title: tr("控制 A 脚输出电平（并持久化）", "Set Pin A output level"),
        method: "POST",
        path: actionPath,
        body: { action: "write", pin: "a", level: 1 },
        responseHint: "{ ok: true, level_a: 1, level_b }",
      },
      {
        id: "gpio_write_b",
        title: tr("控制 B 脚输出电平（并持久化）", "Set Pin B output level"),
        method: "POST",
        path: actionPath,
        body: { action: "write", pin: "b", level: 1 },
        responseHint: "{ ok: true, level_a, level_b: 1 }",
      },
      {
        id: "gpio_write_both",
        title: tr("同时设置 A / B 双脚电平", "Set both A & B levels"),
        method: "POST",
        path: actionPath,
        body: { action: "write", level_a: 1, level_b: 0 },
        responseHint: "{ ok: true, level_a: 1, level_b: 0 }",
      },
    );
  } else if (mode === "adc") {
    docs.push({
      id: "adc_read",
      title: tr("手动采样 A 脚电压 + B 脚电平", "Sample Pin A ADC + Pin B level"),
      method: "POST",
      path: actionPath,
      body: { action: "read" },
      responseHint: "{ ok: true, voltage, raw, level_b }",
    });
  } else if (mode === "pwm") {
    docs.push({
      id: "pwm_duty",
      title: tr("实时调节 PWM 占空比 / 频率", "Set PWM duty cycle / frequency"),
      method: "POST",
      path: actionPath,
      body: { action: "set", duty: Number(settings.duty ?? 50), freq: Number(settings.freq ?? 1000) },
      responseHint: "{ ok: true, duty, freq }",
    });
  } else if (mode === "servo") {
    docs.push({
      id: "servo_angle",
      title: tr("设置舵机角度 (0–180°)", "Set servo angle (0–180°)"),
      method: "POST",
      path: actionPath,
      body: { action: "set", angle: Number(settings.angle ?? 90) },
      responseHint: "{ ok: true, angle, freq: 50 }",
    });
  } else if (mode === "rgb") {
    docs.push(
      {
        id: "rgb_solid",
        title: tr("设置灯带颜色、灯效、亮度与速度", "Set RGB effect, color, brightness & speed"),
        method: "POST",
        path: actionPath,
        body: {
          action: "set",
          effect: String(settings.effect || "solid"),
          color: String(settings.color || "#00aaff"),
          brightness: Number(settings.brightness ?? 64),
          speed: Number(settings.speed ?? 30),
        },
        responseHint: "{ ok: true, count, effect, brightness, color }",
      },
      {
        id: "rgb_pixels",
        title: tr("逐颗像素自定义 RGB 数组", "Set individual RGB pixels"),
        method: "POST",
        path: actionPath,
        body: { action: "pixels", pixels: [[255, 0, 0], [0, 255, 0], [0, 0, 255]] },
        responseHint: "{ ok: true, count: 3, effect: 'solid' }",
      },
    );
  } else if (mode === "i2c") {
    docs.push({
      id: "i2c_scan",
      title: tr("扫描 I2C 总线从机地址", "Scan I2C bus addresses"),
      method: "POST",
      path: actionPath,
      body: { action: "scan" },
      responseHint: "{ ok: true, addresses: [{ address, system }] }",
    });
    if (device === "m5.unit.4relay") {
      docs.push({
        id: "relay4_set",
        title: tr("控制 4Relay 继电器位掩码 (0–15)", "Set 4Relay bitmask (0–15)"),
        method: "POST",
        path: actionPath,
        body: { action: "relay", relay: 1 },
        responseHint: "{ ok: true, relay: 1 }",
      });
    } else if (device === "m5.unit.8encoder") {
      docs.push(
        {
          id: "enc8_rgb",
          title: tr("设置 8Encoder 通道 RGB 灯", "Set 8Encoder RGB LED"),
          method: "POST",
          path: actionPath,
          body: { action: "rgb", index: 0, r: 0, g: 170, b: 255 },
          responseHint: "{ ok: true }",
        },
        {
          id: "enc8_reset",
          title: tr("清零 8Encoder 计数", "Reset 8Encoder count"),
          method: "POST",
          path: actionPath,
          body: { action: "reset", index: 0 },
          responseHint: "{ ok: true }",
        },
      );
    } else if (device === "m5.unit.pahub") {
      docs.push({
        id: "pahub_ch",
        title: tr("切换 PaHub 通道 (0–5)", "Select PaHub channel (0–5)"),
        method: "POST",
        path: actionPath,
        body: { action: "channel", channel: 0 },
        responseHint: "{ ok: true, channel: 0 }",
      });
    }
    if (proto?.actions?.length) {
      for (const act of proto.actions) {
        const body: Record<string, unknown> = { action: act.name };
        if (act.param_type && act.param_type !== "none") {
          body[act.param_key || "value"] = act.param_default ?? (act.param_type === "text" ? "CMD" : act.param_type === "hex" ? "01" : 1);
        }
        docs.push({
          id: `proto_${act.name}`,
          title: act.label || act.description || `${tr("自定义动作", "Custom action")}: ${act.name}`,
          method: "POST",
          path: actionPath,
          body,
          responseHint: act.read_len ? "{ ok: true, hex, ...fields }" : "{ ok: true, tx_hex }",
        });
      }
    }
    docs.push(
      {
        id: "i2c_raw_read",
        title: tr("原始寄存器读取", "Raw I2C write-then-read"),
        method: "POST",
        path: actionPath,
        body: { action: "read", address: 68, register: "2400", hex: "2400", length: 6 },
        responseHint: "{ ok: true, hex: '...' }",
      },
      {
        id: "i2c_raw_write",
        title: tr("原始字节写入", "Raw I2C write"),
        method: "POST",
        path: actionPath,
        body: { action: "write", address: 68, hex: "30A2" },
        responseHint: "{ ok: true }",
      },
    );
  } else if (mode === "uart") {
    if (proto?.actions?.length) {
      for (const act of proto.actions) {
        const body: Record<string, unknown> = { action: act.name };
        if (act.param_type && act.param_type !== "none") {
          body[act.param_key || "value"] = act.param_default ?? (act.param_type === "text" ? "AT" : 1);
        }
        docs.push({
          id: `proto_${act.name}`,
          title: act.label || act.description || `${tr("自定义指令", "Custom command")}: ${act.name}`,
          method: "POST",
          path: actionPath,
          body,
          responseHint: act.read_len ? "{ ok: true, written, rx_hex, ...fields }" : "{ ok: true, written, tx_hex }",
        });
      }
    }
    docs.push(
      {
        id: "uart_write_text",
        title: tr("发送 ASCII 文本（可选等待回包）", "Send UART ASCII text"),
        method: "POST",
        path: actionPath,
        body: { action: "write", text: "HELLO\r\n", read_len: 0 },
        responseHint: "{ ok: true, written }",
      },
      {
        id: "uart_write_hex",
        title: tr("发送原始 HEX 帧（可选附带 CRC）", "Send UART HEX frame"),
        method: "POST",
        path: actionPath,
        body: { action: "write", hex: "01 03 00 00 00 02", append_crc: "modbus16", read_len: 9, wait_ms: 60 },
        responseHint: "{ ok: true, written, rx_hex }",
      },
    );
  } else if (mode === "chain") {
    docs.push(
      {
        id: "chain_rgb",
        title: tr("设置串联节点 RGB 颜色", "Set Chain node RGB color"),
        method: "POST",
        path: actionPath,
        body: { action: "rgb", index: 1, led: 0, color: "#00aaff" },
        responseHint: "{ ok: true }",
      },
      {
        id: "chain_brightness",
        title: tr("设置串联节点灯光亮度", "Set Chain node brightness"),
        method: "POST",
        path: actionPath,
        body: { action: "brightness", index: 1, value: 80 },
        responseHint: "{ ok: true }",
      },
      {
        id: "chain_direction",
        title: tr("切换 Encoder / Angle / Switch 方向", "Set Encoder / Angle / Switch direction"),
        method: "POST",
        path: actionPath,
        body: { action: "direction", index: 1, value: 0 },
        responseHint: "{ ok: true }",
      },
      {
        id: "chain_buzzer",
        title: tr("控制 Chain 蜂鸣器", "Control Chain buzzer"),
        method: "POST",
        path: actionPath,
        body: { action: "buzzer", index: 1, on: true, freq: 1000, duty: 50 },
        responseHint: "{ ok: true }",
      },
    );
  }

  docs.push({
    id: "port_power",
    title: tr("开关该口 5V Grove 供电 / 更新持久化配置", "Toggle 5V power / update port config"),
    method: "PUT",
    path: basePath,
    body: { power: true, mode: mode === "off" ? "gpio_out" : mode, device: device || `port.${mode === "off" ? "gpio_out" : mode}`, settings },
    responseHint: "{ ok: true, ports: [...] }",
  });

  return docs;
}

export function buildCurlCommand(
  baseUrl: string,
  doc: HttpEndpointDoc,
  apiToken: string,
  openPortApi: boolean,
): string {
  const url = `${baseUrl.replace(/\/$/, "")}${doc.path}`;
  const parts = [`curl -X ${doc.method} "${url}"`];
  if (!openPortApi && apiToken) {
    parts.push(`-H "Authorization: Bearer ${apiToken}"`);
  }
  if (doc.body !== undefined) {
    parts.push(`-H "Content-Type: application/json"`);
    parts.push(`-d '${JSON.stringify(doc.body)}'`);
  }
  return parts.join(" ");
}
