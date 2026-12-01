import type { ComponentChildren } from "preact";
import { useEffect, useRef, useState } from "preact/hooks";
import {
  getToken,
  request,
  setToken,
  socketUrl,
  type DeviceProfile,
  type HubConfig,
  type PortConfig,
  type PortState,
  type PowerStatus,
  type SystemInfo,
  type UsbStorageStatus,
  type WifiScanItem,
} from "./api";
import { modeLabel, PortBoard, portMetric, specialPortNote } from "./board";
import { CHAIN_CATALOG, unitImage } from "./device_images";
import { ChainInspector, ChainSummary } from "./chain";
import { getLang, locale, setLang, tr, type Lang } from "./i18n";
import { HttpProtocolTable, ProtocolWorkbench } from "./protocol_editor";

const modeOrder = ["off", "gpio_in", "gpio_out", "adc", "pwm", "servo", "rgb", "i2c", "uart", "chain"];
const PWM_FREQUENCIES = [50, 100, 500, 1000, 2000, 5000, 10000, 20000];

// Label, unit and decimals for common driver metric keys.
const METRIC_LABELS: Record<string, [string, string, number]> = {
  temperature_c: ["温度", "°C", 1],
  humidity: ["湿度", "%", 1],
  pressure_hpa: ["气压", "hPa", 1],
  pressure_pa: ["气压", "Pa", 0],
  gas_kohm: ["气体电阻", "kΩ", 1],
  lux: ["照度", "lx", 1],
  co2_ppm: ["CO₂", "ppm", 0],
  eco2_ppm: ["eCO₂", "ppm", 0],
  tvoc_ppb: ["TVOC", "ppb", 0],
  voltage: ["电压", "V", 3],
  bus_voltage: ["总线电压", "V", 3],
  current_ma: ["电流", "mA", 1],
  distance_mm: ["距离", "mm", 0],
  channel: ["通道", "", 0],
};

function modeName(mode: string): string {
  switch (mode) {
    case "off": return tr("关闭", "Off");
    case "gpio_in": return tr("数字输入", "Digital In");
    case "gpio_out": return tr("数字输出", "Digital Out");
    case "adc": return "ADC";
    case "pwm": return "PWM";
    case "servo": return tr("舵机", "Servo");
    case "rgb": return tr("RGB 灯带", "RGB Strip");
    case "i2c": return "I2C";
    case "uart": return "UART";
    case "chain": return "M5 Chain";
    default: return modeLabel(mode);
  }
}

const defaultDeviceForMode: Record<string, string> = {
  off: "",
  gpio_in: "port.gpio_in",
  gpio_out: "port.gpio_out",
  adc: "port.adc",
  pwm: "port.pwm",
  servo: "port.servo",
  rgb: "port.rgb",
  i2c: "port.i2c",
  uart: "port.uart",
  chain: "port.chain",
};

function defaultSettingsForMode(mode: string): Record<string, unknown> {
  switch (mode) {
    case "gpio_in": return { auto_read: true, pull: true };
    case "gpio_out": return { level_a: false, level_b: false };
    case "adc": return { auto_read: true, pull: true };
    case "pwm": return { pin: "a", freq: 1000, duty: 50 };
    case "servo": return { pin: "a", angle: 90 };
    case "rgb": return { count: 8, order: "grb", brightness: 64, effect: "solid", color: "#00aaff", speed: 30 };
    case "i2c": return { frequency: 100000, fast_i2c: false, auto_read: true };
    case "uart": return { baud: 115200, auto_read: true };
    case "chain": return { baud: 115200 };
    default: return {};
  }
}

function allowedModes(id: number): string[] {
  if (id === 13) return ["off", "i2c"];
  return modeOrder.filter((mode) => mode !== "adc" || id <= 9);
}

function rgbEffectLabel(effect: string): string {
  switch (effect) {
    case "solid": return tr("常亮", "Solid");
    case "rainbow": return tr("彩虹", "Rainbow");
    case "breath": return tr("呼吸", "Breath");
    case "chase": return tr("流水", "Chase");
    case "blink": return tr("闪烁", "Blink");
    case "gradient": return tr("渐变", "Gradient");
    default: return effect;
  }
}

const RGB_ORDERS = ["grb", "rgb", "grbw", "rgbw"] as const;
const I2C_UNIT_IDS = new Set([
  "m5.unit.4relay",
  "m5.unit.8encoder",
  "m5.unit.8angle",
  "m5.unit.pahub",
  "m5.unit.ads1115",
  "m5.unit.bm8563",
]);

function rgbOrderLabel(order: string): string {
  switch (order) {
    case "grb": return tr("GRB（WS2812 默认）", "GRB (WS2812 default)");
    case "rgb": return "RGB";
    case "grbw": return tr("GRBW（SK6812）", "GRBW (SK6812)");
    case "rgbw": return "RGBW";
    default: return order.toUpperCase();
  }
}

function metricNumber(value: unknown, fallback = 0): number {
  const number = Number(value);
  return Number.isFinite(number) ? number : fallback;
}

function metricArray(value: unknown): unknown[] {
  return Array.isArray(value) ? value : [];
}

function hexToRgb(hex: string): { r: number; g: number; b: number } {
  const match = /^#?([0-9a-f]{6})$/i.exec(hex.trim());
  if (!match) return { r: 0, g: 170, b: 255 };
  const value = Number.parseInt(match[1], 16);
  return { r: (value >> 16) & 255, g: (value >> 8) & 255, b: value & 255 };
}

function I2cUnitControls(props: {
  device?: string;
  metrics: Record<string, unknown>;
  onAction: (payload: Record<string, unknown>) => Promise<unknown>;
  compact?: boolean;
  busy?: boolean;
}) {
  const device = props.device || "";
  const compact = Boolean(props.compact);
  const [pending, setPending] = useState("");
  const [ledColor, setLedColor] = useState("#00aaff");
  const [encoderLed, setEncoderLed] = useState(0);
  const [angleLed, setAngleLed] = useState(0);
  const [adsChannel, setAdsChannel] = useState(metricNumber(props.metrics.channel));
  const [adsGain, setAdsGain] = useState(metricNumber(props.metrics.gain, 1));

  useEffect(() => {
    setAdsChannel(metricNumber(props.metrics.channel));
  }, [props.metrics.channel]);

  if (!I2C_UNIT_IDS.has(device)) return null;

  async function act(key: string, payload: Record<string, unknown>) {
    setPending(key);
    try {
      await props.onAction(payload);
    } finally {
      setPending("");
    }
  }

  const disabled = props.busy || Boolean(pending);
  const rgb = hexToRgb(ledColor);

  if (device === "m5.unit.4relay") {
    const relays = metricArray(props.metrics.relays);
    const mask = metricNumber(props.metrics.relay);
    const states = [0, 1, 2, 3].map((channel) => Boolean(Number(relays[channel] ?? ((mask >> channel) & 1))));
    return (
      <div class={`i2c-unit-controls${compact ? " is-compact" : ""}`}>
        <div class="i2c-relay-grid" role="group" aria-label={tr("继电器通道", "Relay channels")}>
          {states.map((on, channel) => (
            <button
              key={channel}
              type="button"
              class={`pin-toggle-btn${on ? " is-high" : ""}`}
              aria-pressed={on}
              disabled={disabled}
              onClick={() => void act(`toggle-${channel}`, { action: "toggle", channel })}
            >
              {compact ? <b>{channel + 1}</b> : (
                <>
                  <span>{tr(`继电器 ${channel + 1}`, `Relay ${channel + 1}`)}</span>
                  <b>{on ? tr("吸合", "ON") : tr("断开", "OFF")}</b>
                </>
              )}
            </button>
          ))}
        </div>
        {!compact && (
          <div class="zoom-controls-bar">
            <button type="button" class="hub-btn small" disabled={disabled} onClick={() => void act("all-on", { action: "relay", relay: 15 })}>{tr("全开", "All on")}</button>
            <button type="button" class="hub-btn small" disabled={disabled} onClick={() => void act("all-off", { action: "relay", relay: 0 })}>{tr("全关", "All off")}</button>
          </div>
        )}
      </div>
    );
  }

  if (device === "m5.unit.8encoder") {
    const counts = metricArray(props.metrics.count);
    const buttons = metricArray(props.metrics.button);
    return (
      <div class={`i2c-unit-controls${compact ? " is-compact" : ""}`}>
        {compact ? (
          <div class="i2c-metric-grid mono">
            {Array.from({ length: 8 }, (_, index) => (
              <span key={index} title={`CH${index + 1}`}>{counts[index] === undefined ? "—" : String(counts[index])}</span>
            ))}
          </div>
        ) : (
          <>
            <div class="i2c-channel-grid">
              {Array.from({ length: 8 }, (_, index) => {
                const pressed = Number(buttons[index]) === 0;
                return (
                  <div class="i2c-channel-card" key={index}>
                    <span>CH{index + 1}</span>
                    <strong class="mono">{counts[index] === undefined ? "—" : String(counts[index])}</strong>
                    <em class={pressed ? "is-high" : ""}>{pressed ? tr("按下", "Pressed") : tr("松开", "Released")}</em>
                    <button type="button" class="inline-mini-btn" disabled={disabled} onClick={() => void act(`reset-${index}`, { action: "reset", index })}>{tr("清零", "Reset")}</button>
                  </div>
                );
              })}
            </div>
            <div class="zoom-controls-bar">
              <button type="button" class="hub-btn small" disabled={disabled} onClick={() => void act("reset-all", { action: "reset_all" })}>{tr("全部清零", "Reset all")}</button>
              <input class="hub-control color" type="color" value={ledColor} aria-label={tr("灯色", "LED color")} onInput={(event) => setLedColor(event.currentTarget.value)} />
              <select class="rgb-mini-select" value={encoderLed} aria-label={tr("灯通道", "LED channel")} onChange={(event) => setEncoderLed(Number(event.currentTarget.value))}>
                {Array.from({ length: 8 }, (_, index) => <option key={index} value={index}>CH{index + 1}</option>)}
              </select>
              <button type="button" class="hub-btn small primary" disabled={disabled} onClick={() => void act("rgb", { action: "rgb", index: encoderLed, ...rgb })}>{tr("设置", "Set")}</button>
            </div>
          </>
        )}
      </div>
    );
  }

  if (device === "m5.unit.8angle") {
    const angles = metricArray(props.metrics.angle);
    const switches = metricArray(props.metrics.switch);
    return (
      <div class={`i2c-unit-controls${compact ? " is-compact" : ""}`}>
        {compact ? (
          <div class="i2c-metric-grid mono">
            {Array.from({ length: 8 }, (_, index) => (
              <span key={index} title={`CH${index + 1}`}>{angles[index] === undefined ? "—" : `${metricNumber(angles[index])}°`}</span>
            ))}
          </div>
        ) : (
          <>
            <div class="i2c-channel-grid">
              {Array.from({ length: 8 }, (_, index) => {
                const on = Boolean(Number(switches[index]));
                return (
                  <div class="i2c-channel-card" key={index}>
                    <span>CH{index + 1}</span>
                    <strong class="mono">{angles[index] === undefined ? "—" : `${metricNumber(angles[index])}°`}</strong>
                    <em class={on ? "is-high" : ""}>{on ? tr("开", "On") : tr("关", "Off")}</em>
                  </div>
                );
              })}
            </div>
            <div class="zoom-controls-bar">
              <input class="hub-control color" type="color" value={ledColor} aria-label={tr("灯色", "LED color")} onInput={(event) => setLedColor(event.currentTarget.value)} />
              <select class="rgb-mini-select" value={angleLed} aria-label={tr("灯索引", "LED index")} onChange={(event) => setAngleLed(Number(event.currentTarget.value))}>
                {Array.from({ length: 9 }, (_, index) => <option key={index} value={index}>{index}</option>)}
              </select>
              <button type="button" class="hub-btn small primary" disabled={disabled} onClick={() => void act("rgb", { action: "rgb", index: angleLed, ...rgb })}>{tr("设置", "Set")}</button>
              <button type="button" class="hub-btn small" disabled={disabled} onClick={() => void act("rgb-all", { action: "rgb_all", ...rgb })}>{tr("全部", "All")}</button>
            </div>
          </>
        )}
      </div>
    );
  }

  if (device === "m5.unit.pahub") {
    const channel = metricNumber(props.metrics.channel);
    return (
      <div class={`i2c-unit-controls${compact ? " is-compact" : ""}`}>
        <label class="i2c-inline-control">
          <span>{tr("通道", "Channel")}</span>
          <select
            class="rgb-mini-select"
            value={String(channel)}
            disabled={disabled}
            onChange={(event) => void act("channel", { action: "channel", channel: Number(event.currentTarget.value) })}
          >
            {Array.from({ length: 6 }, (_, index) => <option key={index} value={index}>{index}</option>)}
          </select>
        </label>
      </div>
    );
  }

  if (device === "m5.unit.ads1115") {
    const voltage = props.metrics.voltage === undefined ? "—" : `${metricNumber(props.metrics.voltage).toFixed(3)} V`;
    if (compact) {
      return <div class="i2c-unit-controls is-compact"><strong class="i2c-voltage mono">{voltage}</strong></div>;
    }
    return (
      <div class="i2c-unit-controls">
        <div class="zoom-controls-bar">
          <label class="i2c-inline-control">
            <span>{tr("通道", "Channel")}</span>
            <select class="rgb-mini-select" value={adsChannel} onChange={(event) => setAdsChannel(Number(event.currentTarget.value))}>
              {[0, 1, 2, 3].map((channel) => <option key={channel} value={channel}>{channel}</option>)}
            </select>
          </label>
          <label class="i2c-inline-control">
            <span>{tr("增益", "Gain")}</span>
            <select class="rgb-mini-select" value={adsGain} onChange={(event) => setAdsGain(Number(event.currentTarget.value))}>
              <option value="0.6666667">2/3</option>
              <option value="1">1</option>
              <option value="2">2</option>
              <option value="4">4</option>
              <option value="8">8</option>
              <option value="16">16</option>
            </select>
          </label>
          <button type="button" class="hub-btn small primary" disabled={disabled} onClick={() => void act("read", { action: "read", channel: adsChannel, gain: adsGain })}>{tr("读取", "Read")}</button>
        </div>
      </div>
    );
  }

  if (device === "m5.unit.bm8563") {
    if (compact) {
      const time = props.metrics.time;
      return <div class="i2c-unit-controls is-compact"><strong class="i2c-voltage mono">{time === undefined || time === null || time === "" ? "—" : String(time)}</strong></div>;
    }
    return (
      <div class="i2c-unit-controls">
        <div class="zoom-controls-bar">
          <button
            type="button"
            class="hub-btn small primary"
            disabled={disabled}
            onClick={() => void act("sync", { action: "sync", epoch: Math.floor(Date.now() / 1000), tz_min: -new Date().getTimezoneOffset() })}
          >
            {tr("同步本机时间", "Sync computer time")}
          </button>
        </div>
      </div>
    );
  }

  return null;
}

function profileDisplayName(profile: DeviceProfile): string {
  switch (profile.id) {
    case "port.i2c": return tr("通用 I2C 总线", "Generic I2C Bus");
    case "i2c.custom": return tr("自定义 I2C 协议", "Custom I2C Protocol");
    case "port.uart": return tr("通用 UART 透传", "Generic UART");
    case "uart.custom": return tr("自定义 UART 协议", "Custom UART Protocol");
    default: return profile.name;
  }
}

function formatI2cAddress(address: number): string {
  return `0x${address.toString(16).toUpperCase().padStart(2, "0")}`;
}

function profileAddressHint(profile: DeviceProfile): string {
  if (profile.chip) return profile.chip;
  return profile.addresses?.length ? profile.addresses.map(formatI2cAddress).join(" / ") : "";
}

function profileOptionLabel(profile: DeviceProfile): string {
  const name = profileDisplayName(profile);
  const hint = profileAddressHint(profile);
  return hint ? `${name} · ${hint}` : name;
}

function metricAddresses(value: unknown): number[] {
  if (!Array.isArray(value)) return [];
  return value
    .map((entry) => (typeof entry === "number" ? entry : (entry && typeof entry === "object" ? Number((entry as Record<string, unknown>).address) : NaN)))
    .filter((address) => Number.isFinite(address));
}

function Notice(props: { children: ComponentChildren; type?: "ok" | "warn" | "error" }) {
  return <div class={`hub-notice ${props.type || ""}`} role="alert">{props.children}</div>;
}

function stopProp(e: Event) {
  e.stopPropagation();
}

export function App() {
  const [lang, setLangState] = useState<Lang>(getLang());
  const [settingsOpen, setSettingsOpen] = useState(false);
  const [info, setInfo] = useState<SystemInfo | null>(null);
  const [ports, setPorts] = useState<PortState[]>([]);
  const [config, setConfig] = useState<HubConfig | null>(null);
  const [catalog, setCatalog] = useState<DeviceProfile[]>([]);
  const [selected, setSelected] = useState(0);
  const [apiToken, setApiToken] = useState("");
  const [error, setError] = useState("");
  const [needLogin, setNeedLogin] = useState(false);
  const [loginError, setLoginError] = useState("");
  const [password, setPassword] = useState("");
  const [wsOnline, setWsOnline] = useState(false);
  const [wsPower, setWsPower] = useState<PowerStatus | null>(null);
  const socketOpen = useRef(false);
  const catalogLoaded = useRef(false);
  const tokenLoaded = useRef(false);
  const resubscribe = useRef<() => void>(() => undefined);

  async function refresh() {
    const infoRequest = request<SystemInfo>("/api/v1/info").then(setInfo);
    const [, state] = await Promise.all([
      infoRequest,
      request<{ ports: PortState[]; config: HubConfig }>("/api/v1/state"),
    ]);
    setPorts(state.ports);
    setConfig((previous) => (previous && JSON.stringify(previous) === JSON.stringify(state.config) ? previous : state.config));
    if (!catalogLoaded.current) {
      const devices = await request<{ devices: DeviceProfile[] }>("/api/v1/devices/catalog");
      setCatalog(devices.devices);
      catalogLoaded.current = true;
    }
    if (!tokenLoaded.current && getToken()) {
      request<{ api_token: string }>("/api/v1/auth/token")
        .then((res) => {
          setApiToken(res.api_token || "");
          tokenLoaded.current = true;
        })
        .catch(() => undefined);
    }
  }

  useEffect(() => {
    let disposed = false;
    let retry: number | undefined;
    let socket: WebSocket | undefined;
    const connect = () => {
      socket = new WebSocket(socketUrl());
      const subscribe = () => socket?.send(JSON.stringify({ type: "subscribe", topics: ["ports", "power"], token: getToken() }));
      resubscribe.current = () => {
        if (socket?.readyState === WebSocket.OPEN) subscribe();
      };
      socket.onopen = subscribe;
      socket.onclose = () => {
        socketOpen.current = false;
        setWsOnline(false);
        if (!disposed) retry = window.setTimeout(connect, 2000);
      };
      socket.onerror = () => socket?.close();
      socket.onmessage = (event) => {
        try {
          const message = JSON.parse(String(event.data));
          if (message.type === "event" && message.topic === "ports" && Array.isArray(message.data)) {
            socketOpen.current = true;
            setWsOnline(true);
            setPorts(message.data);
          } else if (message.type === "event" && message.topic === "power" && message.data && typeof message.data === "object") {
            setWsPower(message.data as PowerStatus);
          }
        } catch {
          // ignore malformed frames
        }
      };
    };
    connect();
    refresh().catch((reason: Error & { status?: number }) => {
      if (reason.status === 401) {
        setToken("");
        setLoginError("");
        setNeedLogin(true);
      } else {
        setError(reason.message);
      }
    });
    const fallback = window.setInterval(() => {
      if (!socketOpen.current) refresh().catch(() => undefined);
    }, 5000);
    return () => {
      disposed = true;
      if (retry) window.clearTimeout(retry);
      window.clearInterval(fallback);
      socket?.close();
    };
  }, []);

  const online = Boolean(wsOnline || (info?.network.primary_url && info.network.primary_url !== "http://0.0.0.0"));

  function handleApiError(reason: unknown) {
    const err = reason as Error & { status?: number };
    if (err.status === 401) {
      setToken("");
      setLoginError("");
      setNeedLogin(true);
      setError("");
      return;
    }
    setError(err.message || tr("请求失败", "Request failed"));
  }

  async function savePort(id: number, patch: Partial<PortConfig>) {
    setError("");
    try {
      const res = await request<{ ports?: PortState[]; config?: HubConfig }>(`/api/v1/ports/${id}`, {
        method: "PUT",
        body: JSON.stringify({ id, ...patch }),
      });
      if (res.ports) setPorts(res.ports);
      if (res.config) setConfig(res.config);
      else await refresh();
    } catch (reason) {
      handleApiError(reason);
      throw reason;
    }
  }

  async function runPortAction(id: number, payload: Record<string, unknown>) {
    setError("");
    try {
      const res = await request<Record<string, unknown>>(`/api/v1/ports/${id}/action`, {
        method: "POST",
        body: JSON.stringify({ id, ...payload }),
      });
      await refresh();
      return res;
    } catch (reason) {
      handleApiError(reason);
      throw reason;
    }
  }

  async function powerOffAll() {
    try {
      await request("/api/v1/ports/power-off-all", { method: "POST", body: "{}" });
      await refresh();
    } catch (reason) {
      handleApiError(reason);
      throw reason;
    }
  }

  async function login() {
    const result = await request<{ token: string }>("/api/v1/auth/login", {
      method: "POST",
      body: JSON.stringify({ password }),
    });
    setToken(result.token);
    tokenLoaded.current = false;
    setNeedLogin(false);
    setLoginError("");
    setPassword("");
    setError("");
    resubscribe.current();
    await refresh();
  }

  return (
    <>
      <header class="hub-topbar" data-lang={lang}>
        <div class="hub-brand">
          <img class="hub-brand-logo" src="/m5stack-logo.svg" alt="M5Stack" />
          <span class="hub-brand-divider" aria-hidden="true" />
          <div class="hub-brand-copy">
            <h1>StamP4X Hub</h1>
            <small>{info?.firmware || "firmware"}</small>
          </div>
        </div>
        <div class="hub-top-actions">
          <div class="hub-connection">
            <span class={`hub-state-dot ${online ? "online" : "offline"}`} aria-hidden="true" />
            <span>{online ? tr("在线", "Online") : tr("离线", "Offline")}</span>
          </div>
          <div class="hub-lang-toggle" role="group" aria-label={tr("界面语言", "Interface language")}>
            <button type="button" class={lang === "zh" ? "active" : ""} aria-pressed={lang === "zh"} onClick={() => { setLang("zh"); setLangState("zh"); }}>中文</button>
            <button type="button" class={lang === "en" ? "active" : ""} aria-pressed={lang === "en"} onClick={() => { setLang("en"); setLangState("en"); }}>EN</button>
          </div>
          <button
            type="button"
            class="settings-button"
            aria-label={tr("打开系统设置", "Open system settings")}
            title={tr("系统设置", "System settings")}
            onClick={() => setSettingsOpen(true)}
          >
            <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 15.5a3.5 3.5 0 1 0 0-7 3.5 3.5 0 0 0 0 7Z" /><path d="M19.4 15a1.7 1.7 0 0 0 .34 1.88l.06.06-1.86 1.86-.06-.06A1.7 1.7 0 0 0 16 18.4a1.7 1.7 0 0 0-1 .6 1.7 1.7 0 0 0-.4 1.1V20h-2.64v-.1A1.7 1.7 0 0 0 11 18.4a1.7 1.7 0 0 0-1.88.34l-.06.06-1.86-1.86.06-.06A1.7 1.7 0 0 0 7.6 15a1.7 1.7 0 0 0-.6-1 1.7 1.7 0 0 0-1.1-.4H6v-2.64h.1A1.7 1.7 0 0 0 7.6 9a1.7 1.7 0 0 0-.34-1.88l-.06-.06 1.86-1.86.06.06A1.7 1.7 0 0 0 11 5.6a1.7 1.7 0 0 0 1-.6 1.7 1.7 0 0 0 .4-1.1V3h2.64v.1A1.7 1.7 0 0 0 16 4.6a1.7 1.7 0 0 0 1.88-.34l.06-.06 1.86 1.86-.06.06A1.7 1.7 0 0 0 19.4 8c.15.4.47.74.86.94.3.15.63.22.96.2h.1v2.64h-.1A1.7 1.7 0 0 0 19.4 15Z" /></svg>
          </button>
        </div>
      </header>

      <main class="hub-main hub-main-board">
        {error && <Notice type="error">{error}</Notice>}

        <BoardPage
          info={info}
          ports={ports}
          config={config}
          catalog={catalog}
          selected={selected}
          setSelected={setSelected}
          apiToken={apiToken}
          wsOnline={wsOnline}
          wsPower={wsPower}
          onRefresh={refresh}
          onSavePort={savePort}
          onAction={runPortAction}
          onPowerOffAll={powerOffAll}
          onError={handleApiError}
        />
      </main>

      {settingsOpen && (
        <SettingsDialog
          info={info}
          config={config}
          apiToken={apiToken}
          onApiTokenChange={setApiToken}
          onClose={() => setSettingsOpen(false)}
          onChanged={refresh}
          onAuthRequired={() => { setLoginError(""); setNeedLogin(true); }}
        />
      )}

      {needLogin && (
        <div class="hub-modal">
          <form
            class="hub-dialog"
            role="dialog"
            aria-modal="true"
            aria-labelledby="login-title"
            onSubmit={(event) => {
              event.preventDefault();
              setLoginError("");
              login().catch((reason: Error) => setLoginError(reason.message));
            }}
          >
            <h2 id="login-title">{tr("登录", "Sign in")}</h2>
            {info?.password_default && (
              <p class="hub-login-hint">{tr("出厂默认密码：12345678（登录后可在设置中修改）", "Factory default password: 12345678 (change it in Settings after signing in)")}</p>
            )}
            <input
              class="hub-control"
              type="password"
              autocomplete="current-password"
              autofocus
              aria-label={tr("管理密码", "Admin password")}
              placeholder={tr("管理密码", "Admin password")}
              value={password}
              onInput={(event) => setPassword(event.currentTarget.value)}
            />
            {loginError && <Notice type="error">{loginError}</Notice>}
            <button class="hub-btn primary block" type="submit">{tr("登录", "Sign in")}</button>
          </form>
        </div>
      )}
    </>
  );
}

function PortCard(props: {
  id: number;
  port?: PortState;
  config?: PortConfig;
  catalog: DeviceProfile[];
  usbActive?: boolean;
  usbMounted?: boolean;
  selected: boolean;
  onExpand: (id: number) => void;
  onSavePort: (id: number, patch: Partial<PortConfig>) => Promise<void>;
  onAction: (id: number, payload: Record<string, unknown>) => Promise<Record<string, unknown>>;
}) {
  const usbMode = props.id === 14 && Boolean(props.usbActive);
  const mode = usbMode ? "usb_msc" : (props.config?.mode || props.port?.mode || "off");
  const settings = props.config?.settings || {};
  const metrics = props.port?.metrics || {};
  const running = usbMode || Boolean(props.port?.power);
  const note = specialPortNote(props.id);
  const modes = allowedModes(props.id);

  // Local slider states for smooth zero-lag dragging on compact cards
  const [rgbCount, setRgbCount] = useState(Number(settings.count ?? 8));
  const [rgbBri, setRgbBri] = useState(Number(settings.brightness ?? 64));
  const [rgbSpeed, setRgbSpeed] = useState(Number(settings.speed ?? 30));
  const [pwmDuty, setPwmDuty] = useState(Number(settings.duty ?? 0));
  const [pwmFreq, setPwmFreq] = useState(Number(settings.freq ?? 1000));
  const [pwmCustom, setPwmCustom] = useState(!PWM_FREQUENCIES.includes(Number(settings.freq ?? 1000)));
  const [servoAngle, setServoAngle] = useState(Number(settings.angle ?? 90));
  const debounceTimer = useRef<number | undefined>(undefined);

  useEffect(() => {
    setRgbCount(Number(settings.count ?? 8));
    setRgbBri(Number(settings.brightness ?? 64));
    setRgbSpeed(Number(settings.speed ?? 30));
    setPwmDuty(Number(settings.duty ?? 0));
    const nextFrequency = Number(settings.freq ?? 1000);
    setPwmFreq(nextFrequency);
    setPwmCustom(!PWM_FREQUENCIES.includes(nextFrequency));
    setServoAngle(Number(settings.angle ?? 90));
  }, [props.id, mode, settings.count, settings.brightness, settings.speed, settings.duty, settings.freq, settings.angle]);

  useEffect(() => () => {
    if (debounceTimer.current) window.clearTimeout(debounceTimer.current);
  }, []);

  function scheduleSettingsPatch(nextPatch: Record<string, unknown>, delayMs = 120) {
    if (debounceTimer.current) window.clearTimeout(debounceTimer.current);
    debounceTimer.current = window.setTimeout(() => {
      void props.onSavePort(props.id, {
        mode,
        device: props.config?.device || defaultDeviceForMode[mode],
        settings: { ...settings, ...nextPatch },
      });
    }, delayMs);
  }

  async function handleModeSelect(nextMode: string) {
    if (nextMode === mode) return;
    if (nextMode === "off") {
      await props.onSavePort(props.id, { power: false, mode: "off", device: "", settings: {} });
    } else {
      const autoPower = mode === "off" ? true : Boolean(props.port?.power ?? true);
      await props.onSavePort(props.id, {
        power: autoPower,
        mode: nextMode,
        device: defaultDeviceForMode[nextMode] || `port.${nextMode}`,
        settings: defaultSettingsForMode(nextMode),
      });
    }
  }

  async function updateSettingsImmediate(patch: Record<string, unknown>, nextDevice?: string) {
    await props.onSavePort(props.id, {
      mode,
      device: nextDevice ?? (props.config?.device || defaultDeviceForMode[mode]),
      settings: { ...settings, ...patch },
    });
  }

  const pinA = props.port?.pin_a;
  const pinB = props.port?.pin_b;
  const levelA = Number(metrics.level_a ?? metrics.level ?? (settings.level_a ? 1 : 0));
  const levelB = Number(metrics.level_b ?? (settings.level_b ? 1 : 0));
  const autoRead = settings.auto_read === undefined ? true : Boolean(settings.auto_read);
  const pullUp = settings.pull === undefined ? true : Boolean(settings.pull);

  const i2cProfiles = mode === "i2c"
    ? props.catalog.filter((item) => item.mode === "i2c")
    : [];
  const foundAddresses = metricAddresses(metrics.found);
  const identified = typeof metrics.suggest === "string" ? i2cProfiles.find((item) => item.id === metrics.suggest) : undefined;
  const addressMatches = foundAddresses.length
    ? i2cProfiles.filter((item) => item.addresses?.some((address) => foundAddresses.includes(address)))
    : [];
  // The firmware reads the chip ID when an address is shared, so its answer goes first.
  const i2cCandidates = identified ? [identified] : addressMatches;
  const metricsError = typeof metrics.error === "string" ? metrics.error : "";
  const runtimeError = props.port?.error || metricsError;
  const managedI2cDevice = mode === "i2c" && I2C_UNIT_IDS.has(props.config?.device || "");

  return (
    <div
      data-port-card={props.id}
      class={`port-card ${props.selected ? "is-selected" : ""} ${running ? "is-running" : "is-idle"} ${mode === "off" ? "is-off" : "is-configured"} ${runtimeError ? "is-error" : ""}`}
      onClick={() => props.onExpand(props.id)}
    >
      <div class="port-card-head">
        <div class="port-head-left">
          <span class="port-id">P.{String(props.id).padStart(2, "0")}</span>
        </div>
        <div class="port-head-right" onClick={stopProp}>
          <label class="port-power" title={tr("Grove 5V 供电开关", "Grove 5V power toggle")}>
            <span>5V</span>
            <input
              type="checkbox"
              checked={Boolean(props.port?.power)}
              onChange={(e) => void props.onSavePort(props.id, { power: e.currentTarget.checked })}
            />
            <i class="port-power-track" aria-hidden="true" />
          </label>
          <button
            type="button"
            class="port-expand-btn"
            title={tr("弹出完整配置与 HTTP 协议表", "Expand full settings & HTTP protocol")}
            aria-label={tr("展开详情", "Expand")}
            onClick={() => props.onExpand(props.id)}
          >
            ⤢
          </button>
        </div>
      </div>
      <div class="port-chip-row">
        {pinA !== undefined && <span class="port-pin-chip mono">G{pinA}/G{pinB}</span>}
        {note && <span class="port-special-chip" title={note.text}>{note.short}</span>}
      </div>

      {/* Mode dropdown directly on card */}
      <div class="port-mode-row" onClick={stopProp}>
        {usbMode ? (
          <div class="port-usb-pill">{tr("USB-A 存储独占中", "USB-A Storage Active")}</div>
        ) : (
          <select
            class="port-mode-select"
            aria-label={tr("接口功能", "Interface mode")}
            value={mode}
            onChange={(e) => void handleModeSelect(e.currentTarget.value)}
          >
            {modeOrder.map((m) => (
              <option key={m} value={m} disabled={!modes.includes(m)}>
                {modeName(m)}{!modes.includes(m) ? tr(" (不支持)", " (N/A)") : ""}
              </option>
            ))}
          </select>
        )}
      </div>

      {/* Inline per-mode body */}
      <div class="port-card-body">
        {usbMode ? (
          <div class="port-summary-box">
            <strong>{props.usbMounted ? tr("U 盘已挂载", "Drive Mounted") : tr("等待插入 U 盘", "Waiting for Drive")}</strong>
          </div>
        ) : mode === "off" ? (
          <div class="port-off-hint" aria-hidden="true" />
        ) : mode === "gpio_in" ? (
          <div class="port-inline-stack" onClick={stopProp}>
            <div class="dual-pin-row">
              <div class={`pin-badge ${levelA ? "is-high" : "is-low"}`}>
                <span class="mono">A·G{pinA}</span>
                <b>{levelA ? tr("高 1", "H 1") : tr("低 0", "L 0")}</b>
              </div>
              <div class={`pin-badge ${levelB ? "is-high" : "is-low"}`}>
                <span class="mono">B·G{pinB}</span>
                <b>{levelB ? tr("高 1", "H 1") : tr("低 0", "L 0")}</b>
              </div>
            </div>
            <div class="inline-checks-row">
              <label class="inline-check">
                <input type="checkbox" checked={autoRead} onChange={(e) => void updateSettingsImmediate({ auto_read: e.currentTarget.checked })} />
                <span>{tr("自动读", "Auto")}</span>
              </label>
              <label class="inline-check">
                <input type="checkbox" checked={pullUp} onChange={(e) => void updateSettingsImmediate({ pull: e.currentTarget.checked })} />
                <span>{tr("上拉", "Pull-up")}</span>
              </label>
              {!autoRead && (
                <button type="button" class="inline-mini-btn" onClick={() => void props.onAction(props.id, { action: "read" })}>
                  {tr("读取", "Read")}
                </button>
              )}
            </div>
          </div>
        ) : mode === "gpio_out" ? (
          <div class="port-inline-stack" onClick={stopProp}>
            <div class="dual-pin-row">
              <button
                type="button"
                class={`pin-toggle-btn ${levelA ? "is-high" : "is-low"}`}
                onClick={() => void props.onAction(props.id, { action: "write", pin: "a", level: levelA ? 0 : 1 })}
              >
                <span class="mono">A·G{pinA}</span>
                <b>{levelA ? tr("高 1", "HIGH") : tr("低 0", "LOW")}</b>
              </button>
              <button
                type="button"
                class={`pin-toggle-btn ${levelB ? "is-high" : "is-low"}`}
                onClick={() => void props.onAction(props.id, { action: "write", pin: "b", level: levelB ? 0 : 1 })}
              >
                <span class="mono">B·G{pinB}</span>
                <b>{levelB ? tr("高 1", "HIGH") : tr("低 0", "LOW")}</b>
              </button>
            </div>
          </div>
        ) : mode === "adc" ? (
          <div class="port-inline-stack" onClick={stopProp}>
            <div class="adc-card-values">
              <strong class="adc-card-voltage mono">{metrics.voltage !== undefined ? `${Number(metrics.voltage).toFixed(2)}V` : "—"}</strong>
              <span class="adc-card-raw mono">{tr("原始", "Raw")} {metrics.raw ?? "—"}</span>
            </div>
            <div class="adc-card-digital">
              <span class="mono">B·G{pinB}</span>
              <b>{levelB ? tr("高 1", "HIGH 1") : tr("低 0", "LOW 0")}</b>
            </div>
            <div class="inline-checks-row">
              <label class="inline-check">
                <input type="checkbox" checked={autoRead} onChange={(e) => void updateSettingsImmediate({ auto_read: e.currentTarget.checked })} />
                <span>{tr("自动读", "Auto")}</span>
              </label>
              <label class="inline-check">
                <input type="checkbox" checked={pullUp} onChange={(e) => void updateSettingsImmediate({ pull: e.currentTarget.checked })} />
                <span>{tr("B上拉", "B Pull")}</span>
              </label>
              {!autoRead && (
                <button type="button" class="inline-mini-btn" onClick={() => void props.onAction(props.id, { action: "read" })}>
                  {tr("读取", "Read")}
                </button>
              )}
            </div>
          </div>
        ) : mode === "rgb" ? (
          <div class="port-inline-rgb" onClick={stopProp}>
            <div class="rgb-inline-top">
              <input
                type="color"
                class="rgb-mini-color"
                title={tr("灯带颜色", "Strip color")}
                value={String(settings.color || "#00aaff")}
                onInput={(e) => scheduleSettingsPatch({ color: e.currentTarget.value }, 80)}
              />
              <select
                class="rgb-mini-select"
                value={String(settings.effect || "solid")}
                onChange={(e) => void updateSettingsImmediate({ effect: e.currentTarget.value })}
              >
                {["solid", "rainbow", "breath", "chase", "blink", "gradient"].map((ef) => (
                  <option key={ef} value={ef}>{rgbEffectLabel(ef)}</option>
                ))}
              </select>
            </div>
            <div class="rgb-count-order-row">
              <label class="rgb-mini-count" title={tr("灯珠数量", "LED count")}>
                <input
                  type="number"
                  min="1"
                  max="512"
                  value={rgbCount}
                  onInput={(e) => {
                    const c = Math.min(512, Math.max(1, Number(e.currentTarget.value) || 1));
                    setRgbCount(c);
                    scheduleSettingsPatch({ count: c }, 220);
                  }}
                />
                <span>{tr("灯", "px")}</span>
              </label>
              <span>{tr("线序", "Order")}</span>
              <select
                class="rgb-mini-select"
                title={tr("颜色线序", "Color order")}
                value={String(settings.order || "grb")}
                onChange={(e) => void updateSettingsImmediate({ order: e.currentTarget.value })}
              >
                {RGB_ORDERS.map((order) => (
                  <option key={order} value={order}>{rgbOrderLabel(order)}</option>
                ))}
              </select>
            </div>
            <div class="rgb-inline-slider">
              <span>{tr("亮度", "Bri")}</span>
              <input
                type="range"
                min="0"
                max="255"
                value={rgbBri}
                onInput={(e) => {
                  const b = Number(e.currentTarget.value);
                  setRgbBri(b);
                  scheduleSettingsPatch({ brightness: b }, 100);
                }}
              />
              <b class="mono">{rgbBri}</b>
            </div>
            {String(settings.effect || "solid") !== "solid" && (
              <div class="rgb-inline-slider">
                <span>{tr("速度", "Spd")}</span>
                <input
                  type="range"
                  min="1"
                  max="100"
                  value={rgbSpeed}
                  onInput={(e) => {
                    const speed = Number(e.currentTarget.value);
                    setRgbSpeed(speed);
                    scheduleSettingsPatch({ speed }, 100);
                  }}
                />
                <b class="mono">{rgbSpeed}</b>
              </div>
            )}
          </div>
        ) : mode === "pwm" ? (
          <div class="port-inline-stack" onClick={stopProp}>
            <div class="card-segment" role="group" aria-label={tr("PWM 输出引脚", "PWM output pin")}>
              <button type="button" class={String(settings.pin || "a") === "a" ? "is-active" : ""} onClick={() => void updateSettingsImmediate({ pin: "a" })}>
                A · G{pinA ?? "—"}
              </button>
              <button type="button" class={String(settings.pin || "a") === "b" ? "is-active" : ""} onClick={() => void updateSettingsImmediate({ pin: "b" })}>
                B · G{pinB ?? "—"}
              </button>
            </div>
            <div class="card-frequency-row">
              <select
                class="rgb-mini-select"
                value={pwmCustom ? "custom" : String(pwmFreq)}
                onChange={(e) => {
                  if (e.currentTarget.value === "custom") {
                    setPwmCustom(true);
                    return;
                  }
                  const next = Number(e.currentTarget.value);
                  setPwmCustom(false);
                  setPwmFreq(next);
                  scheduleSettingsPatch({ freq: next }, 80);
                }}
              >
                {PWM_FREQUENCIES.map((frequency) => (
                  <option key={frequency} value={frequency}>{frequency >= 1000 ? `${frequency / 1000}k` : frequency} Hz</option>
                ))}
                <option value="custom">{tr("自定义", "Custom")}</option>
              </select>
              {pwmCustom && (
                <input
                  class="rgb-mini-number"
                  type="number"
                  min="1"
                  max="40000"
                  value={pwmFreq}
                  aria-label={tr("自定义频率", "Custom frequency")}
                  onInput={(e) => {
                    const next = Math.max(1, Number(e.currentTarget.value) || 1);
                    setPwmCustom(true);
                    setPwmFreq(next);
                    scheduleSettingsPatch({ freq: next }, 220);
                  }}
                />
              )}
              <b class="mono">{pwmDuty}%</b>
            </div>
            <input
              type="range"
              class="card-full-range"
              min="0"
              max="100"
              value={pwmDuty}
              aria-label={tr("PWM 占空比", "PWM duty")}
              onInput={(e) => {
                const duty = Number(e.currentTarget.value);
                setPwmDuty(duty);
                scheduleSettingsPatch({ duty }, 80);
              }}
            />
          </div>
        ) : mode === "servo" ? (
          <div class="port-inline-stack" onClick={stopProp}>
            <div class="card-segment" role="group" aria-label={tr("舵机输出引脚", "Servo output pin")}>
              <button type="button" class={String(settings.pin || "a") === "a" ? "is-active" : ""} onClick={() => void updateSettingsImmediate({ pin: "a" })}>
                A · G{pinA ?? "—"}
              </button>
              <button type="button" class={String(settings.pin || "a") === "b" ? "is-active" : ""} onClick={() => void updateSettingsImmediate({ pin: "b" })}>
                B · G{pinB ?? "—"}
              </button>
            </div>
            <div class="rgb-inline-slider">
              <span class="mono">50Hz</span>
              <b class="mono">{servoAngle}°</b>
            </div>
            <input
              type="range"
              class="card-full-range"
              min="0"
              max="180"
              value={servoAngle}
              aria-label={tr("舵机角度", "Servo angle")}
              onInput={(e) => {
                const angle = Number(e.currentTarget.value);
                setServoAngle(angle);
                scheduleSettingsPatch({ angle }, 80);
              }}
            />
          </div>
        ) : mode === "i2c" ? (
          <div class="port-inline-stack i2c-card-stack" onClick={stopProp}>
            <div class="inline-device-select-row">
              {unitImage(props.config?.device) && (
                <img
                  class="device-thumb-sm"
                  src={unitImage(props.config?.device)}
                  alt={props.config?.device || ""}
                  loading="lazy"
                />
              )}
              <select
                class="rgb-mini-select block-select"
                value={props.config?.device || "port.i2c"}
                onChange={(e) => void updateSettingsImmediate({}, e.currentTarget.value)}
              >
                {i2cProfiles.map((profile) => (
                  <option key={profile.id} value={profile.id}>{profileOptionLabel(profile)}</option>
                ))}
              </select>
            </div>
            {foundAddresses.length > 0 && (
              <div class="i2c-found-line">
                {tr("总线上发现：", "Found: ")}<b class="mono">{foundAddresses.map(formatI2cAddress).join(" / ")}</b>
              </div>
            )}
            {metricsError && <div class="i2c-card-error" title={metricsError}>{metricsError}</div>}
            {!metricsError && !managedI2cDevice && (
              <strong class="inline-reading-text i2c-card-reading" title={portMetric(props.port, props.config)}>
                {portMetric(props.port, props.config)}
              </strong>
            )}
            {!metricsError && managedI2cDevice && (
              <I2cUnitControls
                device={props.config?.device}
                metrics={metrics}
                onAction={(payload) => props.onAction(props.id, payload)}
                compact
              />
            )}
            {i2cCandidates.length > 0 && (() => {
              const candidate = i2cCandidates.find((profile) => profile.id !== props.config?.device) || i2cCandidates[0];
              if (candidate.id === props.config?.device) return null;
              return (
                <div class="i2c-switch-row">
                  <button type="button" class="inline-mini-btn" onClick={() => void updateSettingsImmediate({}, candidate.id)}>
                    {tr(`切换为 ${profileDisplayName(candidate)}`, `Use ${profileDisplayName(candidate)}`)}
                  </button>
                </div>
              );
            })()}
          </div>
        ) : mode === "chain" ? (
          <ChainSummary devices={Array.isArray(metrics.devices) ? (metrics.devices as Array<Record<string, unknown>>) : []} />
        ) : (
          <div class="port-summary-box">
            <strong class="inline-reading-text" title={portMetric(props.port, props.config)}>
              {portMetric(props.port, props.config)}
            </strong>
          </div>
        )}
      </div>

      {props.port?.error && (
        <div class="port-card-err" title={props.port.error}>{props.port.error}</div>
      )}
    </div>
  );
}

function BoardPage(props: {
  info: SystemInfo | null;
  ports: PortState[];
  config: HubConfig | null;
  catalog: DeviceProfile[];
  selected: number;
  setSelected: (id: number) => void;
  apiToken: string;
  wsOnline: boolean;
  wsPower: PowerStatus | null;
  onRefresh: () => Promise<void>;
  onSavePort: (id: number, patch: Partial<PortConfig>) => Promise<void>;
  onAction: (id: number, payload: Record<string, unknown>) => Promise<Record<string, unknown>>;
  onPowerOffAll: () => Promise<void>;
  onError: (reason: unknown) => void;
}) {
  const [expandedId, setExpandedId] = useState<number | null>(null);
  const [closingZoom, setClosingZoom] = useState(false);
  const [zoomVars, setZoomVars] = useState<Record<string, string>>({});
  const [ledOpen, setLedOpen] = useState(false);
  const [ledBusy, setLedBusy] = useState(false);

  const ledR = Boolean(props.info?.led?.r);
  const ledG = Boolean(props.info?.led?.g);
  const ledB = Boolean(props.info?.led?.b);

  function computeZoomOrigin(id: number): Record<string, string> {
    const el = document.querySelector<HTMLElement>(`[data-port-card="${id}"]`);
    if (!el) return {};
    const rect = el.getBoundingClientRect();
    if (rect.width === 0 || rect.height === 0) return {};
    const cx = rect.left + rect.width / 2;
    const cy = rect.top + rect.height / 2;
    const vx = window.innerWidth / 2;
    const vy = window.innerHeight / 2;
    const modalW = Math.min(820, window.innerWidth - 32);
    const modalH = Math.min(720, window.innerHeight - 32);
    return {
      "--zoom-dx": `${Math.round(cx - vx)}px`,
      "--zoom-dy": `${Math.round(cy - vy)}px`,
      "--zoom-sx": Math.max(0.18, rect.width / modalW).toFixed(3),
      "--zoom-sy": Math.max(0.18, rect.height / modalH).toFixed(3),
    };
  }

  function openZoomCard(id: number) {
    props.setSelected(id);
    setZoomVars(computeZoomOrigin(id));
    setClosingZoom(false);
    setExpandedId(id);
  }

  function closeZoomCard() {
    if (expandedId === null || closingZoom) return;
    setZoomVars(computeZoomOrigin(expandedId));
    setClosingZoom(true);
    window.setTimeout(() => {
      setExpandedId(null);
      setClosingZoom(false);
    }, 180);
  }

  useEffect(() => {
    if (expandedId === null && !ledOpen) return;
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === "Escape") {
        if (expandedId !== null) closeZoomCard();
        setLedOpen(false);
      }
    };
    window.addEventListener("keydown", onKeyDown);
    return () => window.removeEventListener("keydown", onKeyDown);
  }, [expandedId, closingZoom, ledOpen]);

  async function applyBoardLed(payload: Record<string, unknown>) {
    setLedBusy(true);
    try {
      await request("/api/v1/system/led", { method: "POST", body: JSON.stringify(payload) });
      await props.onRefresh();
    } catch (reason) {
      props.onError(reason);
    } finally {
      setLedBusy(false);
    }
  }

  const byId = new Map(props.ports.map((port) => [port.id, port]));
  const leftCards = [0, 4, 1, 5, 2, 6, 3, 7];
  const rightCards = [8, 12, 9, 13, 10, 14, 11, 15];
  const mobileCards = Array.from({ length: 16 }, (_, id) => id);

  const cardProps = (id: number) => ({
    id,
    port: byId.get(id),
    config: props.config?.ports.find((item) => item.id === id),
    catalog: props.catalog,
    usbActive: id === 14 && Boolean(props.info?.usb_enabled),
    usbMounted: id === 14 && Boolean(props.info?.usb_mounted),
    selected: props.selected === id,
    onExpand: openZoomCard,
    onSavePort: props.onSavePort,
    onAction: props.onAction,
  });

  const activeZoomId = expandedId ?? props.selected;
  const zoomConfig = props.config?.ports.find((item) => item.id === activeZoomId);
  const zoomRuntime = byId.get(activeZoomId);

  return (
    <section class="halo-page">
      <div class="halo-board">
        <section class="halo-side halo-side-left">
          <div class="halo-card-grid">
            {leftCards.map((id) => <PortCard key={id} {...cardProps(id)} />)}
          </div>
        </section>

        <section class="halo-center" aria-label={tr("网络、板卡与电源", "Network, board and power")}>
          <NetworkCard info={props.info} />

          <div class="halo-stage">
            <div class="halo-board3d">
              <PortBoard
                ports={props.ports}
                config={props.config?.ports || []}
                selected={props.selected}
                onSelect={openZoomCard}
                onSelectLed={() => setLedOpen(true)}
                onSelectUsb={() => openZoomCard(14)}
                ledColor={props.info?.led?.color || "#00ff00"}
                usbEnabled={Boolean(props.info?.usb_enabled)}
                usbMounted={Boolean(props.info?.usb_mounted)}
                ethernetUp={Boolean(props.info?.network?.transports.find((item) => item.name === "ethernet")?.link)}
              />
            </div>
          </div>

          <PowerCard ports={props.ports} wsOnline={props.wsOnline} wsPower={props.wsPower} onPowerOffAll={props.onPowerOffAll} />
        </section>

        <section class="halo-side halo-side-right">
          <div class="halo-card-grid">
            {rightCards.map((id) => <PortCard key={id} {...cardProps(id)} />)}
          </div>
        </section>

        <section class="halo-mobile-grid" aria-label={tr("端口", "Ports")}>
          {mobileCards.map((id) => <PortCard key={id} {...cardProps(id)} />)}
        </section>
      </div>

      {ledOpen && (
        <div class="settings-modal" onClick={(event) => { if (event.currentTarget === event.target) setLedOpen(false); }}>
          <div class="hub-dialog led-dialog" role="dialog" aria-modal="true" aria-label={tr("板载三色指示灯", "On-board Status LEDs")}>
            <div class="led-dialog-head">
              <h2>{tr("板载三色指示灯", "On-board Status LEDs")}</h2>
              <button type="button" class="bench-close" aria-label={tr("关闭", "Close")} onClick={() => setLedOpen(false)}>×</button>
            </div>
            <p class="bench-empty-inline">
              {props.info?.led?.auto
                ? tr("当前模式：自动网络状态指示（拨动任意开关即切为手动控制）", "Mode: Auto network status (toggling any LED switches to manual)")
                : tr("当前模式：手动控制", "Mode: Manual")}
            </p>
            <div class="led-switches">
              <label class="led-switch-row">
                <span class="led-switch-label">
                  <i class="led-dot" style={{ background: ledR ? "#ef4444" : "#cbd5e1", boxShadow: ledR ? "0 0 8px #ef4444" : "none" }} />
                  <b>{tr("红灯 RED", "Red LED")}</b>
                  <small class="mono">PM1_LED</small>
                </span>
                <span class="port-power">
                  <input type="checkbox" checked={ledR} disabled={ledBusy} onChange={(e) => void applyBoardLed({ mode: "manual", r: e.currentTarget.checked, g: ledG, b: ledB })} />
                  <i class="port-power-track" aria-hidden="true" />
                </span>
              </label>
              <label class="led-switch-row">
                <span class="led-switch-label">
                  <i class="led-dot" style={{ background: ledG ? "#22c55e" : "#cbd5e1", boxShadow: ledG ? "0 0 8px #22c55e" : "none" }} />
                  <b>{tr("绿灯 GREEN", "Green LED")}</b>
                  <small class="mono">PM1_G4</small>
                </span>
                <span class="port-power">
                  <input type="checkbox" checked={ledG} disabled={ledBusy} onChange={(e) => void applyBoardLed({ mode: "manual", r: ledR, g: e.currentTarget.checked, b: ledB })} />
                  <i class="port-power-track" aria-hidden="true" />
                </span>
              </label>
              <label class="led-switch-row">
                <span class="led-switch-label">
                  <i class="led-dot" style={{ background: ledB ? "#3b82f6" : "#cbd5e1", boxShadow: ledB ? "0 0 8px #3b82f6" : "none" }} />
                  <b>{tr("蓝灯 BLUE", "Blue LED")}</b>
                  <small class="mono">PM1_G0</small>
                </span>
                <span class="port-power">
                  <input type="checkbox" checked={ledB} disabled={ledBusy} onChange={(e) => void applyBoardLed({ mode: "manual", r: ledR, g: ledG, b: e.currentTarget.checked })} />
                  <i class="port-power-track" aria-hidden="true" />
                </span>
              </label>
            </div>
            <div class="led-picker-row">
              <button type="button" class="hub-btn small" disabled={ledBusy} onClick={() => void applyBoardLed({ mode: "manual", r: true, g: true, b: true })}>{tr("全开", "All on")}</button>
              <button type="button" class="hub-btn small" disabled={ledBusy} onClick={() => void applyBoardLed({ mode: "manual", r: false, g: false, b: false })}>{tr("全关", "All off")}</button>
              <button type="button" class="hub-btn small primary" disabled={ledBusy} onClick={() => void applyBoardLed({ mode: "auto" })}>{tr("恢复自动", "Auto")}</button>
            </div>
          </div>
        </div>
      )}

      {expandedId !== null && zoomConfig && (
        <div
          class={`zoom-backdrop ${closingZoom ? "is-closing" : ""}`}
          onClick={(e) => {
            if (e.currentTarget === e.target) closeZoomCard();
          }}
        >
          <div
            class={`zoom-card-modal ${closingZoom ? "is-closing" : ""}`}
            style={zoomVars}
            role="dialog"
            aria-modal="true"
            aria-label={`PORT.${activeZoomId}`}
          >
            <ZoomPortInspector
              config={zoomConfig}
              runtime={zoomRuntime}
              catalog={props.catalog}
              baseUrl={props.info?.network?.primary_url || location.origin}
              apiToken={props.apiToken}
              openPortApi={Boolean(props.config?.open_port_api ?? props.info?.open_port_api)}
              usbEnabled={Boolean(props.info?.usb_enabled)}
              usbMounted={Boolean(props.info?.usb_mounted)}
              onSavePort={props.onSavePort}
              onAction={props.onAction}
              onRefresh={props.onRefresh}
              onStep={(delta) => {
                const next = (activeZoomId + delta + 16) % 16;
                props.setSelected(next);
                setZoomVars(computeZoomOrigin(next));
                setExpandedId(next);
              }}
              onClose={closeZoomCard}
              onError={props.onError}
            />
          </div>
        </div>
      )}
    </section>
  );
}

function ZoomPortInspector(props: {
  config: PortConfig;
  runtime?: PortState;
  catalog: DeviceProfile[];
  baseUrl: string;
  apiToken: string;
  openPortApi: boolean;
  usbEnabled: boolean;
  usbMounted: boolean;
  onSavePort: (id: number, patch: Partial<PortConfig>) => Promise<void>;
  onAction: (id: number, payload: Record<string, unknown>) => Promise<Record<string, unknown>>;
  onRefresh: () => Promise<void>;
  onStep: (delta: number) => void;
  onClose: () => void;
  onError: (reason: unknown) => void;
}) {
  const { config, runtime } = props;
  const id = config.id;
  const mode = config.mode || "off";
  const settings = config.settings || {};
  const metrics = runtime?.metrics || {};
  const usbExclusive = id === 14 && props.usbEnabled;
  const note = specialPortNote(id);
  const modes = allowedModes(id);

  const [actionBusy, setActionBusy] = useState(false);
  const [result, setResult] = useState("");
  const [resultTone, setResultTone] = useState<"idle" | "ok" | "error">("idle");
  const [i2cAddressHex, setI2cAddressHex] = useState("0x44");
  const [i2cRegister, setI2cRegister] = useState("00");
  const [i2cData, setI2cData] = useState("00");
  const [i2cLength, setI2cLength] = useState(2);
  const [uartText, setUartText] = useState("HELLO\r\n");
  const [uartHex, setUartHex] = useState("");

  const debounceRef = useRef<number | undefined>(undefined);
  useEffect(() => () => {
    if (debounceRef.current) window.clearTimeout(debounceRef.current);
  }, []);

  function markResult(text: string, tone: "ok" | "error" = "ok") {
    const ts = new Date().toLocaleTimeString(locale(), { hour12: false });
    setResult(`${ts}  ${text}`);
    setResultTone(tone);
  }

  async function changeMode(nextMode: string) {
    if (nextMode === mode) return;
    if (nextMode === "off") {
      await props.onSavePort(id, { power: false, mode: "off", device: "", settings: {} });
    } else {
      await props.onSavePort(id, {
        power: mode === "off" ? true : Boolean(runtime?.power ?? true),
        mode: nextMode,
        device: defaultDeviceForMode[nextMode] || `port.${nextMode}`,
        settings: defaultSettingsForMode(nextMode),
      });
    }
  }

  async function patchSettings(patch: Record<string, unknown>, nextDevice?: string) {
    await props.onSavePort(id, {
      mode,
      device: nextDevice ?? (config.device || defaultDeviceForMode[mode]),
      settings: { ...settings, ...patch },
    });
  }

  function patchSettingsDebounced(patch: Record<string, unknown>, delay = 100) {
    if (debounceRef.current) window.clearTimeout(debounceRef.current);
    debounceRef.current = window.setTimeout(() => {
      void patchSettings(patch);
    }, delay);
  }

  async function execAction(payload: Record<string, unknown>): Promise<Record<string, unknown>> {
    setActionBusy(true);
    try {
      const res = await props.onAction(id, payload);
      markResult(JSON.stringify(res, null, 2), "ok");
      return res;
    } catch (err) {
      const message = (err as Error).message;
      markResult(message, "error");
      return { ok: false, error: message };
    } finally {
      setActionBusy(false);
    }
  }

  const detectedAddresses = metricAddresses(metrics.addresses);
  const foundAddresses = metricAddresses(metrics.found);
  const metricsError = typeof metrics.error === "string" ? metrics.error : "";
  const parsedI2cAddress = Number.parseInt(i2cAddressHex.trim().replace(/^0x/i, ""), 16);
  const validI2cAddress = Number.isFinite(parsedI2cAddress) && parsedI2cAddress >= 1 && parsedI2cAddress <= 126;

  const chainDevices = Array.isArray(metrics.devices) ? (metrics.devices as Array<Record<string, unknown>>) : [];
  const chainNowMs = Number(metrics.now_ms) || undefined;
  const chainReady = metrics.ready === undefined ? true : Boolean(metrics.ready);

  const levelA = Number(metrics.level_a ?? metrics.level ?? (settings.level_a ? 1 : 0));
  const levelB = Number(metrics.level_b ?? (settings.level_b ? 1 : 0));
  const autoRead = settings.auto_read === undefined ? true : Boolean(settings.auto_read);
  const pullUp = settings.pull === undefined ? true : Boolean(settings.pull);

  const i2cProfiles = props.catalog.filter((item) => item.mode === "i2c");
  const candidateProfiles = (foundAddresses.length ? foundAddresses : detectedAddresses).length
    ? i2cProfiles.filter((item) => item.addresses?.some((address) => (foundAddresses.length ? foundAddresses : detectedAddresses).includes(address)))
    : [];
  const identifiedId = typeof metrics.suggest === "string" ? metrics.suggest : "";
  if (identifiedId) candidateProfiles.sort((a, b) => Number(b.id === identifiedId) - Number(a.id === identifiedId));
  const managedI2cDevice = I2C_UNIT_IDS.has(config.device || "");
  const hiddenI2cMetricKeys = new Set(["addresses", "found", "error", "suggest"]);
  if (config.device === "m5.unit.4relay") {
    hiddenI2cMetricKeys.add("relay");
    hiddenI2cMetricKeys.add("relays");
  } else if (config.device === "m5.unit.8encoder") {
    ["count", "button", "switch", "fw"].forEach((key) => hiddenI2cMetricKeys.add(key));
  } else if (config.device === "m5.unit.8angle") {
    ["angle", "switch", "fw"].forEach((key) => hiddenI2cMetricKeys.add(key));
  } else if (config.device === "m5.unit.pahub") {
    hiddenI2cMetricKeys.add("channel");
  } else if (config.device === "m5.unit.ads1115") {
    ["raw", "channel", "gain"].forEach((key) => hiddenI2cMetricKeys.add(key));
  }

  return (
    <div class="zoom-inspector">
      <header class="zoom-head">
        <div class="zoom-head-left">
          <strong>PORT.{String(id).padStart(2, "0")}</strong>
          <span class="zoom-pins mono">A:G{runtime?.pin_a ?? "—"} · B:G{runtime?.pin_b ?? "—"}</span>
          {note && <span class="bench-special-chip" title={note.text}>{note.short}</span>}
        </div>
        <div class="zoom-head-right">
          {!usbExclusive && (
            <select
              class="zoom-mode-select"
              value={mode}
              onChange={(e) => void changeMode(e.currentTarget.value)}
            >
              {modeOrder.map((m) => (
                <option key={m} value={m} disabled={!modes.includes(m)}>
                  {modeName(m)}
                </option>
              ))}
            </select>
          )}
          <label class="bench-power" title={tr("Grove 5V 供电", "Grove 5V Power")}>
            <span>5V</span>
            <input
              type="checkbox"
              checked={Boolean(runtime?.power)}
              onChange={(e) => void props.onSavePort(id, { power: e.currentTarget.checked })}
            />
            <i />
          </label>
          <div class="bench-step-group">
            <button type="button" class="bench-close" title={tr("上一端口", "Previous")} onClick={() => props.onStep(-1)}>‹</button>
            <button type="button" class="bench-close" title={tr("下一端口", "Next")} onClick={() => props.onStep(1)}>›</button>
          </div>
          <button type="button" class="bench-close" aria-label={tr("关闭", "Close")} onClick={props.onClose}>×</button>
        </div>
      </header>

      {(note || runtime?.warnings?.length || runtime?.error) && (
        <div class={`bench-warning${runtime?.error ? " is-error" : ""}`}>
          <b>{runtime?.error ? "ERROR" : tr("复用提示", "Pin Note")}</b>
          <span>{runtime?.error || note?.text || runtime?.warnings?.[0]}</span>
        </div>
      )}

      <div class="zoom-body">
        {id === 14 && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("USB-A 本地存储（U 盘）", "USB-A Local Storage (U-Disk)")} <small>G26/G27</small></div>
            <UsbStoragePanel onChanged={props.onRefresh} onError={props.onError} />
          </section>
        )}

        {!usbExclusive && mode === "off" && (
          <section class="zoom-section">
            <div class="bench-empty-inline">
              {tr("当前端口已关闭。请在右上角下拉框选择接口功能。", "Port is currently off. Choose a mode from the header dropdown.")}
            </div>
          </section>
        )}

        {!usbExclusive && mode === "gpio_in" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("双引脚数字输入状态与配置", "Dual-Pin Digital Input")}</div>
            <div class="zoom-dual-cards">
              <div class={`zoom-pin-card ${levelA ? "is-high" : "is-low"}`}>
                <span class="mono">PIN A · GPIO {runtime?.pin_a}</span>
                <strong>{levelA ? tr("高电平 (1)", "HIGH (1)") : tr("低电平 (0)", "LOW (0)")}</strong>
              </div>
              <div class={`zoom-pin-card ${levelB ? "is-high" : "is-low"}`}>
                <span class="mono">PIN B · GPIO {runtime?.pin_b}</span>
                <strong>{levelB ? tr("高电平 (1)", "HIGH (1)") : tr("低电平 (0)", "LOW (0)")}</strong>
              </div>
            </div>
            <div class="zoom-controls-bar">
              <label class="inline-check large">
                <input type="checkbox" checked={autoRead} onChange={(e) => void patchSettings({ auto_read: e.currentTarget.checked })} />
                <span>{tr("开启后台自动读取 (500ms)", "Auto-poll (500ms)")}</span>
              </label>
              <label class="inline-check large">
                <input type="checkbox" checked={pullUp} onChange={(e) => void patchSettings({ pull: e.currentTarget.checked })} />
                <span>{tr("启用内部上拉电阻", "Internal Pull-up")}</span>
              </label>
              <button type="button" class="hub-btn small" disabled={actionBusy} onClick={() => void execAction({ action: "read" })}>
                {tr("立即读取一次", "Read Now")}
              </button>
            </div>
          </section>
        )}

        {!usbExclusive && mode === "gpio_out" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("双引脚数字输出直控（状态自动持久化为开机初始电平）", "Dual-Pin Digital Output")}</div>
            <div class="zoom-dual-cards">
              <div class={`zoom-pin-card ${levelA ? "is-high" : "is-low"}`}>
                <span class="mono">PIN A · GPIO {runtime?.pin_a}</span>
                <strong>{levelA ? tr("当前输出：高 (1)", "Output: HIGH (1)") : tr("当前输出：低 (0)", "Output: LOW (0)")}</strong>
                <div class="zoom-pin-btns">
                  <button type="button" class={`hub-btn small ${levelA ? "primary" : ""}`} onClick={() => void execAction({ action: "write", pin: "a", level: 1 })}>{tr("输出高", "Set High")}</button>
                  <button type="button" class={`hub-btn small ${!levelA ? "primary" : ""}`} onClick={() => void execAction({ action: "write", pin: "a", level: 0 })}>{tr("输出低", "Set Low")}</button>
                </div>
              </div>
              <div class={`zoom-pin-card ${levelB ? "is-high" : "is-low"}`}>
                <span class="mono">PIN B · GPIO {runtime?.pin_b}</span>
                <strong>{levelB ? tr("当前输出：高 (1)", "Output: HIGH (1)") : tr("当前输出：低 (0)", "Output: LOW (0)")}</strong>
                <div class="zoom-pin-btns">
                  <button type="button" class={`hub-btn small ${levelB ? "primary" : ""}`} onClick={() => void execAction({ action: "write", pin: "b", level: 1 })}>{tr("输出高", "Set High")}</button>
                  <button type="button" class={`hub-btn small ${!levelB ? "primary" : ""}`} onClick={() => void execAction({ action: "write", pin: "b", level: 0 })}>{tr("输出低", "Set Low")}</button>
                </div>
              </div>
            </div>
          </section>
        )}

        {!usbExclusive && mode === "adc" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("模拟采样 (A脚) + 数字阈值输入 (B脚)", "ADC (Pin A) + Digital Input (Pin B)")}</div>
            <div class="zoom-dual-cards">
              <div class="zoom-pin-card is-adc">
                <span class="mono">PIN A · GPIO {runtime?.pin_a} (12-bit ADC)</span>
                <strong>{metrics.voltage !== undefined ? `${Number(metrics.voltage).toFixed(3)} V` : "—"}</strong>
                <small class="mono">Raw: {metrics.raw !== undefined ? String(metrics.raw) : "—"} / 4095</small>
              </div>
              <div class={`zoom-pin-card ${levelB ? "is-high" : "is-low"}`}>
                <span class="mono">PIN B · GPIO {runtime?.pin_b} (Digital In)</span>
                <strong>{levelB ? tr("高电平 (1)", "HIGH (1)") : tr("低电平 (0)", "LOW (0)")}</strong>
                <small>{tr("兼容 AO+DO 双输出传感器模块", "Supports AO+DO dual-output sensors")}</small>
              </div>
            </div>
            <div class="zoom-controls-bar">
              <label class="inline-check large">
                <input type="checkbox" checked={autoRead} onChange={(e) => void patchSettings({ auto_read: e.currentTarget.checked })} />
                <span>{tr("自动读取", "Auto-read")}</span>
              </label>
              <label class="inline-check large">
                <input type="checkbox" checked={pullUp} onChange={(e) => void patchSettings({ pull: e.currentTarget.checked })} />
                <span>{tr("开启 B 脚上拉", "Pin B Pull-up")}</span>
              </label>
              <button type="button" class="hub-btn small" disabled={actionBusy} onClick={() => void execAction({ action: "read" })}>
                {tr("立即采样", "Sample Now")}
              </button>
            </div>
          </section>
        )}

        {!usbExclusive && mode === "rgb" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("RGB 灯带完整配置（即时生效）", "RGB Strip Configuration")}</div>
            <div class="rgb-full-grid">
              <label class="hub-field">
                <span>{tr("灯珠数量 (1–512)", "LED Count")}</span>
                <input
                  class="hub-control"
                  type="number"
                  min="1"
                  max="512"
                  value={Number(settings.count ?? 8)}
                  onInput={(e) => patchSettingsDebounced({ count: Math.min(512, Math.max(1, Number(e.currentTarget.value) || 1)) }, 180)}
                />
              </label>
              <label class="hub-field">
                <span>{tr("颜色线序", "Color Order")}</span>
                <select
                  class="hub-control"
                  value={String(settings.order || "grb")}
                  onChange={(e) => void patchSettings({ order: e.currentTarget.value })}
                >
                  {RGB_ORDERS.map((order) => <option key={order} value={order}>{rgbOrderLabel(order)}</option>)}
                </select>
              </label>
              <label class="hub-field">
                <span>{tr("灯效功能", "Effect")}</span>
                <select
                  class="hub-control"
                  value={String(settings.effect || "solid")}
                  onChange={(e) => void patchSettings({ effect: e.currentTarget.value })}
                >
                  {["solid", "rainbow", "breath", "chase", "blink", "gradient"].map((ef) => (
                    <option key={ef} value={ef}>{rgbEffectLabel(ef)}</option>
                  ))}
                </select>
              </label>
              <label class="hub-field">
                <span>{tr("主颜色", "Color")}</span>
                <div class="rgb-color-row">
                  <input
                    type="color"
                    class="hub-control color"
                    value={String(settings.color || "#00aaff")}
                    onInput={(e) => patchSettingsDebounced({ color: e.currentTarget.value }, 80)}
                  />
                  <div class="chain-swatches">
                    {["#ff3b30", "#ff9500", "#ffcc00", "#34c759", "#00c7be", "#007aff", "#af52de", "#ffffff"].map((hex) => (
                      <button key={hex} type="button" class="chain-swatch" style={{ background: hex }} onClick={() => void patchSettings({ color: hex })} />
                    ))}
                  </div>
                </div>
              </label>
              <label class="hub-field">
                <span>{tr("亮度", "Brightness")}: <b class="mono">{Number(settings.brightness ?? 64)}</b> / 255</span>
                <input
                  type="range"
                  class="hub-range"
                  min="0"
                  max="255"
                  value={Number(settings.brightness ?? 64)}
                  onInput={(e) => patchSettingsDebounced({ brightness: Number(e.currentTarget.value) }, 80)}
                />
              </label>
              <label class="hub-field">
                <span>{tr("动画速度", "Speed")}: <b class="mono">{Number(settings.speed ?? 30)}</b> / 100</span>
                <input
                  type="range"
                  class="hub-range"
                  min="1"
                  max="100"
                  value={Number(settings.speed ?? 30)}
                  onInput={(e) => patchSettingsDebounced({ speed: Number(e.currentTarget.value) }, 80)}
                />
              </label>
            </div>
            <div class="zoom-controls-bar">
              <button type="button" class="hub-btn small" onClick={() => void patchSettings({ brightness: 0 })}>{tr("灯带全灭 (亮度=0)", "Lights Off")}</button>
              <button type="button" class="hub-btn small" onClick={() => void patchSettings({ effect: "rainbow", brightness: 96 })}>{tr("一键彩虹灯效", "Rainbow")}</button>
            </div>
          </section>
        )}

        {!usbExclusive && (mode === "pwm" || mode === "servo") && (
          <section class="zoom-section">
            <div class="bench-section-head">{mode === "servo" ? tr("舵机控制 (50Hz 标准脉宽)", "Servo Control (50Hz)") : tr("PWM 输出控制", "PWM Output")}</div>
            <div class="rgb-full-grid">
              <label class="hub-field">
                <span>{tr("输出引脚", "Output Pin")}</span>
                <select
                  class="hub-control"
                  value={String(settings.pin || "a")}
                  onChange={(e) => void patchSettings({ pin: e.currentTarget.value })}
                >
                  <option value="a">Pin A (G{runtime?.pin_a})</option>
                  <option value="b">Pin B (G{runtime?.pin_b})</option>
                </select>
              </label>
              {mode === "pwm" ? (
                <>
                  <label class="hub-field">
                    <span>{tr("频率 (Hz)", "Frequency (Hz)")}</span>
                    <input
                      class="hub-control"
                      type="number"
                      min="1"
                      max="40000"
                      value={Number(settings.freq ?? 1000)}
                      onInput={(e) => patchSettingsDebounced({ freq: Math.max(1, Number(e.currentTarget.value) || 1000) }, 220)}
                    />
                  </label>
                  <label class="hub-field" style={{ gridColumn: "1 / -1" }}>
                    <span>{tr("占空比", "Duty Cycle")}: <b class="mono">{Number(settings.duty ?? 0)}%</b></span>
                    <input
                      type="range"
                      class="hub-range"
                      min="0"
                      max="100"
                      value={Number(settings.duty ?? 0)}
                      onInput={(e) => patchSettingsDebounced({ duty: Number(e.currentTarget.value) }, 80)}
                    />
                  </label>
                </>
              ) : (
                <label class="hub-field">
                  <span>{tr("角度", "Angle")}: <b class="mono">{Number(settings.angle ?? 90)}°</b></span>
                  <input
                    type="range"
                    class="hub-range"
                    min="0"
                    max="180"
                    value={Number(settings.angle ?? 90)}
                    onInput={(e) => patchSettingsDebounced({ angle: Number(e.currentTarget.value) }, 80)}
                  />
                </label>
              )}
            </div>
            {mode === "servo" && (
              <div class="zoom-controls-bar">
                {[0, 45, 90, 135, 180].map((deg) => (
                  <button key={deg} type="button" class="hub-btn small" onClick={() => void patchSettings({ angle: deg })}>{deg}°</button>
                ))}
              </div>
            )}
          </section>
        )}

        {!usbExclusive && mode === "i2c" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("I2C 驱动、总线扫描与协议工作台", "I2C Driver, Bus Scan & Protocol Workbench")}</div>
            <div class="rgb-full-grid">
              <label class="hub-field">
                <span>{tr("驱动型号 / 协议模式", "Driver / Protocol")}</span>
                <div class="device-select-with-thumb">
                  {unitImage(config.device) && (
                    <img
                      class="device-thumb-md"
                      src={unitImage(config.device)}
                      alt={config.device}
                    />
                  )}
                  <select
                    class="hub-control"
                    value={config.device || "port.i2c"}
                    onChange={(e) => void patchSettings({}, e.currentTarget.value)}
                  >
                    {i2cProfiles.map((profile) => (
                      <option key={profile.id} value={profile.id}>{profileOptionLabel(profile)}</option>
                    ))}
                  </select>
                </div>
              </label>
              <label class="hub-field">
                <span>{tr("I2C 时钟频率", "Bus Clock")}</span>
                <select
                  class="hub-control"
                  value={String(settings.frequency ?? 100000)}
                  onChange={(e) => void patchSettings({ frequency: Number(e.currentTarget.value) })}
                >
                  <option value="50000">50 kHz</option>
                  <option value="100000">100 kHz</option>
                  <option value="400000">400 kHz</option>
                </select>
              </label>
            </div>
            <div class="unit-visual-picker">
              <small class="unit-picker-label">{tr("内置 M5 Unit 快捷选择", "M5 Unit Quick Select")}</small>
              <div class="unit-picker-grid">
                {i2cProfiles
                  .filter((p) => Boolean(unitImage(p.id)))
                  .map((p) => {
                    const active = (config.device || "port.i2c") === p.id;
                    const matched = candidateProfiles.some((c) => c.id === p.id);
                    return (
                      <button
                        key={p.id}
                        type="button"
                        class={`unit-pick-card${active ? " is-active" : ""}${matched ? " is-matched" : ""}`}
                        onClick={() => void patchSettings({}, p.id)}
                        title={p.note ? `${profileOptionLabel(p)} · ${p.note}` : profileOptionLabel(p)}
                      >
                        <img src={unitImage(p.id)} alt={profileDisplayName(p)} loading="lazy" />
                        <span class="unit-pick-name">{profileDisplayName(p)}</span>
                        <small>{profileAddressHint(p) || (p.note || "")}</small>
                      </button>
                    );
                  })}
              </div>
            </div>
            <div class="zoom-controls-bar">
              {id !== 13 && (
                <label class="inline-check large">
                  <input type="checkbox" checked={Boolean(settings.fast_i2c)} onChange={(e) => void patchSettings({ fast_i2c: e.currentTarget.checked })} />
                  <span>{tr("启用硬件 I2C1（全局限 1 路）", "Hardware I2C1 (1 port max)")}</span>
                </label>
              )}
              <label class="inline-check large">
                <input type="checkbox" checked={autoRead} onChange={(e) => void patchSettings({ auto_read: e.currentTarget.checked })} />
                <span>{tr("自动轮询", "Auto-poll")}</span>
              </label>
              <button type="button" class="hub-btn small" disabled={actionBusy} onClick={() => void execAction({ action: "scan" })}>
                {tr("扫描 I2C 总线", "Scan Bus")}
              </button>
            </div>

            {metricsError && <div class="i2c-inline-error">{metricsError}</div>}
            {foundAddresses.length > 0 && (
              <div class="i2c-found-panel">
                <span>{tr("总线上发现：", "Found on bus: ")}<b class="mono">{foundAddresses.map(formatI2cAddress).join(" / ")}</b></span>
                {candidateProfiles.some((profile) => profile.id !== config.device) && (
                  <div class="i2c-switch-row">
                    {candidateProfiles.filter((profile) => profile.id !== config.device).map((profile) => (
                      <button key={profile.id} type="button" class="hub-btn small" onClick={() => void patchSettings({}, profile.id)}>
                        {tr(`切换为 ${profileDisplayName(profile)}`, `Use ${profileDisplayName(profile)}`)}
                      </button>
                    ))}
                  </div>
                )}
              </div>
            )}
            {detectedAddresses.length > 0 && (
              <div class="bench-candidates">
                <small>{tr("扫描到的 I2C 地址（点击填入调试器）：", "Detected I2C addresses:")}</small>
                <div>
                  {detectedAddresses.map((addr) => {
                    const hex = `0x${addr.toString(16).toUpperCase().padStart(2, "0")}`;
                    const isSys = id === 13 && (addr === 0x40 || addr === 0x4f || addr === 0x6e);
                    return (
                      <button key={addr} type="button" class={`mono${isSys ? " is-sys" : ""}`} disabled={isSys} onClick={() => setI2cAddressHex(hex)}>
                        {hex}{isSys ? tr(" (系统)", " (sys)") : ""}
                      </button>
                    );
                  })}
                </div>
              </div>
            )}

            {candidateProfiles.some((profile) => profile.id !== config.device) && (
              <div class="bench-candidates">
                <small>{tr("匹配内置传感器型号（点击直接切换）：", "Matched built-in drivers:")}</small>
                <div>
                  {candidateProfiles.filter((profile) => profile.id !== config.device).map((p) => (
                    <button key={p.id} type="button" class="candidate-with-thumb" onClick={() => void patchSettings({}, p.id)}>
                      {unitImage(p.id) && <img src={unitImage(p.id)} alt="" />}
                      <span>{profileDisplayName(p)}</span>
                    </button>
                  ))}
                </div>
              </div>
            )}

            {/* Live metrics display */}
            {Object.keys(metrics).some((key) => !hiddenI2cMetricKeys.has(key)) && (
              <dl class="zoom-metrics-strip">
                {Object.entries(metrics)
                  .filter(([key]) => !hiddenI2cMetricKeys.has(key))
                  .map(([k, v]) => {
                    const known = METRIC_LABELS[k];
                    const text = typeof v === "number"
                      ? `${Number.isInteger(v) ? v : v.toFixed(known?.[2] ?? 2)}${known?.[1] ? ` ${known[1]}` : ""}`
                      : typeof v === "object" ? JSON.stringify(v) : String(v);
                    return (
                      <div key={k}><dt title={k}>{known ? tr(known[0], k) : k}</dt><dd class="mono">{text}</dd></div>
                    );
                  })}
              </dl>
            )}

            {managedI2cDevice && (
              <I2cUnitControls
                device={config.device}
                metrics={metrics}
                onAction={execAction}
                busy={actionBusy}
              />
            )}

            {/* Raw I2C debug bar */}
            <details class="raw-debug-details">
              <summary>{tr("原始 I2C 寄存器读写调试", "Raw I2C Register Read/Write")}</summary>
              <div class="bench-test-fields">
                <label class="hub-field"><span>{tr("从机地址 HEX", "Addr HEX")}</span><input class="hub-control mono" value={i2cAddressHex} onInput={(e) => setI2cAddressHex(e.currentTarget.value)} /></label>
                <label class="hub-field"><span>{tr("写寄存器/命令 HEX", "Reg HEX")}</span><input class="hub-control mono" value={i2cRegister} onInput={(e) => setI2cRegister(e.currentTarget.value)} /></label>
                <label class="hub-field"><span>{tr("读取字节数", "Read Len")}</span><input class="hub-control" type="number" min="1" max="64" value={i2cLength} onInput={(e) => setI2cLength(Number(e.currentTarget.value))} /></label>
                <label class="hub-field"><span>{tr("纯写入 HEX", "Write HEX")}</span><input class="hub-control mono" value={i2cData} onInput={(e) => setI2cData(e.currentTarget.value)} /></label>
              </div>
              <div class="zoom-controls-bar">
                <button type="button" class="hub-btn small" disabled={actionBusy || !validI2cAddress} onClick={() => void execAction({ action: "read", address: parsedI2cAddress, register: i2cRegister, hex: i2cRegister, length: i2cLength })}>{tr("写寄存器并读取", "Read Register")}</button>
                <button type="button" class="hub-btn small" disabled={actionBusy || !validI2cAddress} onClick={() => void execAction({ action: "write", address: parsedI2cAddress, hex: i2cData })}>{tr("写入字节", "Write Bytes")}</button>
              </div>
            </details>

            <ProtocolWorkbench
              portId={id}
              config={config}
              runtime={runtime}
              scannedAddresses={detectedAddresses}
              onSavePort={props.onSavePort}
            />
          </section>
        )}

        {!usbExclusive && mode === "uart" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("UART 串口配置、收发调试与协议工作台", "UART Console & Protocol Workbench")}</div>
            <div class="rgb-full-grid">
              <label class="hub-field">
                <span>{tr("串口工作模式", "UART Mode")}</span>
                <select
                  class="hub-control"
                  value={config.device || "port.uart"}
                  onChange={(e) => void patchSettings({}, e.currentTarget.value)}
                >
                  <option value="port.uart">{tr("通用串口透传", "Raw UART Pass-through")}</option>
                  <option value="uart.custom">{tr("自定义 UART / Modbus 协议", "Custom UART / Modbus Protocol")}</option>
                </select>
              </label>
              <label class="hub-field">
                <span>{tr("波特率 (bps)", "Baud Rate")}</span>
                <select
                  class="hub-control mono"
                  value={String(settings.baud ?? 115200)}
                  onChange={(e) => void patchSettings({ baud: Number(e.currentTarget.value) })}
                >
                  {[4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600].map((b) => (
                    <option key={b} value={b}>{b}</option>
                  ))}
                </select>
              </label>
            </div>

            {Object.keys(metrics).length > 0 && (
              <dl class="zoom-metrics-strip">
                {Object.entries(metrics).map(([k, v]) => (
                  <div key={k}><dt class="mono">{k}</dt><dd class="mono">{String(v || "—")}</dd></div>
                ))}
              </dl>
            )}

            <div class="uart-send-grid">
              <div class="chain-config-row">
                <input class="hub-control wide mono" value={uartText} placeholder="HELLO\r\n" onInput={(e) => setUartText(e.currentTarget.value)} />
                <button type="button" class="hub-btn small" disabled={actionBusy} onClick={() => void execAction({ action: "write", text: uartText })}>{tr("发送文本", "Send Text")}</button>
              </div>
              <div class="chain-config-row">
                <input class="hub-control wide mono" value={uartHex} placeholder="HEX: 01 03 00 00 00 02" onInput={(e) => setUartHex(e.currentTarget.value)} />
                <button type="button" class="hub-btn small" disabled={actionBusy || !uartHex.trim()} onClick={() => void execAction({ action: "write", hex: uartHex, read_len: 32, wait_ms: 60 })}>{tr("发送 HEX", "Send HEX")}</button>
                <button type="button" class="hub-btn small" disabled={actionBusy} onClick={() => void execAction({ action: "clear" })}>{tr("清空接收", "Clear RX")}</button>
              </div>
            </div>

            <ProtocolWorkbench
              portId={id}
              config={config}
              runtime={runtime}
              scannedAddresses={[]}
              onSavePort={props.onSavePort}
            />
          </section>
        )}

        {!usbExclusive && mode === "chain" && (
          <section class="zoom-section">
            <div class="bench-section-head">{tr("M5 Chain 串联总线工作台", "M5 Chain Bus Inspector")}</div>
            {chainDevices.length === 0 ? (
              <div class="chain-empty-wrap">
                <div class="bench-empty-inline">{tr("尚未检测到 Chain 串联设备。", "No Chain devices detected.")}</div>
                <div class="unit-visual-picker">
                  <small class="unit-picker-label">{tr("支持自动枚举的 M5 Chain 模块", "Supported M5 Chain Modules")}</small>
                  <div class="unit-picker-grid chain-ref-grid">
                    {CHAIN_CATALOG.map((item) => (
                      <div key={item.type} class="unit-pick-card is-static" title={`${item.name} (0x${item.type.toString(16).padStart(4, "0")})`}>
                        <img src={item.image} alt={item.name} loading="lazy" />
                        <span class="unit-pick-name">{item.name}</span>
                        <small class="mono">0x{item.type.toString(16).padStart(4, "0")}</small>
                      </div>
                    ))}
                  </div>
                </div>
              </div>
            ) : (
              <ChainInspector
                devices={chainDevices}
                nowMs={chainNowMs}
                ready={chainReady}
                busy={actionBusy}
                onAction={execAction}
              />
            )}
          </section>
        )}

        {result && <div class={`bench-test-result mono ${resultTone}`}>{result}</div>}

        {/* HTTP Control Protocol Table for ALL active modes */}
        {!usbExclusive && mode !== "off" && (
          <HttpProtocolTable
            portId={id}
            config={config}
            runtime={runtime}
            baseUrl={props.baseUrl}
            apiToken={props.apiToken}
            openPortApi={props.openPortApi}
            onRefresh={props.onRefresh}
          />
        )}
      </div>
    </div>
  );
}

function UsbStoragePanel(props: { onChanged: () => Promise<void>; onError: (reason: unknown) => void }) {
  const [usb, setUsb] = useState<UsbStorageStatus | null>(null);
  const [busy, setBusy] = useState(false);
  const [intervalSec, setIntervalSec] = useState(5);
  const [otaConfirm, setOtaConfirm] = useState(false);
  const [dirPath, setDirPath] = useState("");
  const [entries, setEntries] = useState<Array<{ name: string; type: "dir" | "file"; size: number }>>([]);
  const [note, setNote] = useState<{ tone: "ok" | "error"; text: string } | null>(null);

  async function loadDir(path: string) {
    try {
      const res = await request<{ path: string; entries: Array<{ name: string; type: "dir" | "file"; size: number }> }>("/api/v1/usb/files", {
        method: "POST",
        body: JSON.stringify({ path }),
      });
      setDirPath(res.path || "");
      setEntries(res.entries || []);
    } catch {
      // ignore transient failures
    }
  }

  async function loadUsb() {
    try {
      const next = await request<UsbStorageStatus>("/api/v1/usb");
      setUsb(next);
      if (next.log_interval_s) setIntervalSec(next.log_interval_s);
      if (next.mounted) void loadDir(dirPath);
      else {
        setDirPath("");
        setEntries([]);
      }
    } catch {
      // ignore transient failures
    }
  }

  useEffect(() => {
    void loadUsb();
    const timer = window.setInterval(() => void loadUsb(), 2500);
    return () => window.clearInterval(timer);
  }, [dirPath]);

  async function run(path: string, body: Record<string, unknown>, okText: string) {
    setBusy(true);
    setNote(null);
    try {
      const res = await request<UsbStorageStatus>(path, { method: "POST", body: JSON.stringify(body) });
      if (res && typeof res.enabled === "boolean") setUsb(res);
      await props.onChanged();
      if (res?.mounted) await loadDir(dirPath);
      setNote({ tone: "ok", text: okText });
    } catch (reason) {
      setNote({ tone: "error", text: (reason as Error).message });
      props.onError(reason);
    } finally {
      setBusy(false);
    }
  }

  const token = getToken();
  const enabled = Boolean(usb?.enabled);
  const mounted = Boolean(usb?.mounted);
  const parentPath = dirPath.includes("/") ? dirPath.slice(0, dirPath.lastIndexOf("/")) : "";

  return (
    <div class="usb-panel">
      <div class="usb-top-row">
        <div class="usb-state-copy">
          <b>{mounted ? tr("U 盘已挂载", "USB Drive Mounted") : enabled ? tr("等待插入 U 盘…", "Waiting for USB drive…") : tr("USB-A 存储未开启", "USB-A Storage Off")}</b>
          <small>
            {mounted
              ? `${[usb?.vendor, usb?.product].filter(Boolean).join(" ") || "FAT"} · ${usb?.free_mb ?? 0} / ${usb?.capacity_mb ?? 0} MB`
              : tr("开启后将供电 USB-A 5V 并独享 PORT.14 (G26/G27)", "Powers USB-A 5V and exclusively uses PORT.14 (G26/G27)")}
          </small>
        </div>
        <label class="port-power">
          <span>{enabled ? "ON" : "OFF"}</span>
          <input
            type="checkbox"
            checked={enabled}
            disabled={busy}
            onChange={(e) => void run("/api/v1/usb/enable", { enabled: e.currentTarget.checked }, e.currentTarget.checked ? tr("USB-A 存储已开启", "USB-A storage enabled") : tr("USB-A 存储已关闭", "USB-A storage disabled"))}
          />
          <i class="port-power-track" aria-hidden="true" />
        </label>
      </div>

      {usb?.error && <div class="bench-test-result error">{usb.error}</div>}

      {mounted && (
        <>
          <div class="usb-block">
            <div class="chain-subhead">
              <span>{tr("离线 CSV 数据记录仪", "Offline CSV Data Logger")}</span>
              <small>{usb?.logging ? tr(`记录中 · ${usb.log_file} (${usb.log_rows ?? 0} 行)`, `Logging · ${usb.log_file}`) : tr("未记录", "Idle")}</small>
            </div>
            <div class="chain-config-row">
              <span class="chain-config-label">{tr("周期(秒)", "Interval(s)")}</span>
              <input class="hub-control compact" type="number" min="1" max="3600" value={intervalSec} onInput={(e) => setIntervalSec(Number(e.currentTarget.value))} />
              {usb?.logging ? (
                <button type="button" class="hub-btn small danger" disabled={busy} onClick={() => void run("/api/v1/usb/log", { enabled: false }, tr("已停止 CSV 记录", "CSV logging stopped"))}>{tr("停止记录", "Stop")}</button>
              ) : (
                <button type="button" class="hub-btn small primary" disabled={busy} onClick={() => void run("/api/v1/usb/log", { enabled: true, interval_s: intervalSec }, tr("已开始 CSV 记录", "CSV logging started"))}>{tr("开始记录", "Start")}</button>
              )}
            </div>
          </div>

          <div class="usb-block">
            <div class="chain-subhead"><span>{tr("配置克隆与离线 OTA", "Config Clone & Offline OTA")}</span></div>
            <div class="chain-config-row">
              <button type="button" class="hub-btn small" disabled={busy} onClick={() => void run("/api/v1/usb/config/export", {}, tr("已导出到 /usb/hub-config.json", "Exported to /usb/hub-config.json"))}>{tr("导出配置到 U 盘", "Export config")}</button>
              <button type="button" class="hub-btn small" disabled={busy || !usb?.has_config} onClick={() => void run("/api/v1/usb/config/import", {}, tr("已从 U 盘导入并应用配置", "Imported config from USB"))}>{tr("从 U 盘导入配置", "Import config")}</button>
            </div>
            <div class="chain-config-row">
              <label class="usb-ota-check">
                <input type="checkbox" checked={otaConfirm} onChange={(e) => setOtaConfirm(e.currentTarget.checked)} />
                <span>{tr("确认刷写 /usb/stamp4x_hub.bin", "Confirm flash /usb/stamp4x_hub.bin")}</span>
              </label>
              <button type="button" class="hub-btn small danger" disabled={busy || !otaConfirm || !usb?.has_ota} onClick={() => void run("/api/v1/usb/ota", { confirm: "yes", file: "stamp4x_hub.bin" }, tr("离线 OTA 完成，设备即将重启", "Offline OTA complete, restarting"))}>
                {tr("U 盘离线 OTA", "USB Offline OTA")}
              </button>
            </div>
          </div>

          <div class="usb-block">
            <div class="chain-subhead">
              <span class="mono">{tr("U 盘文件浏览", "Drive Browser")}: /{dirPath}</span>
              <div class="usb-browser-actions">
                {dirPath && <button type="button" class="chain-clear-btn" onClick={() => void loadDir(parentPath)}>{tr("上一级", "Up")}</button>}
                <button type="button" class="chain-clear-btn" onClick={() => void loadDir(dirPath)}>{tr("刷新", "Refresh")}</button>
              </div>
            </div>
            {entries.length === 0 ? (
              <div class="bench-empty-inline">{tr("当前目录为空。", "This directory is empty.")}</div>
            ) : (
              <ul class="chain-event-list">
                {entries.map((entry) => {
                  const fullRel = dirPath ? `${dirPath}/${entry.name}` : entry.name;
                  return (
                    <li key={fullRel}>
                      <span class="chain-event-tag">{entry.type === "dir" ? tr("目录", "DIR") : tr("文件", "FILE")}</span>
                      {entry.type === "dir" ? (
                        <button type="button" class="usb-dir-btn mono" onClick={() => void loadDir(fullRel)}>{entry.name}/</button>
                      ) : (
                        <span class="chain-event-text mono">{entry.name}</span>
                      )}
                      {entry.type === "file" && (
                        <>
                          <small class="mono">{entry.size >= 1048576 ? `${(entry.size / 1048576).toFixed(2)} MB` : entry.size >= 1024 ? `${(entry.size / 1024).toFixed(1)} KB` : `${entry.size} B`}</small>
                          <a class="chain-clear-btn" href={`/api/v1/usb/download?file=${encodeURIComponent(fullRel)}&token=${encodeURIComponent(token)}`} download={entry.name}>{tr("下载", "Download")}</a>
                        </>
                      )}
                    </li>
                  );
                })}
              </ul>
            )}
          </div>
        </>
      )}

      {note && <div class={`bench-test-result ${note.tone}`}>{note.text}</div>}
    </div>
  );
}

function NetworkCard(props: { info: SystemInfo | null }) {
  const network = props.info?.network;
  const ethernet = network?.transports.find((item) => item.name === "ethernet");
  const sta = network?.transports.find((item) => item.name === "wifi_sta");
  const ap = network?.transports.find((item) => item.name === "wifi_ap");
  const [copied, setCopied] = useState<"ethernet" | "sta" | "ap" | "mdns" | null>(null);
  const copiedTimer = useRef<number | undefined>(undefined);

  useEffect(() => () => {
    if (copiedTimer.current) window.clearTimeout(copiedTimer.current);
  }, []);

  async function copyText(key: "ethernet" | "sta" | "ap" | "mdns", value?: string) {
    if (!value || value === "0.0.0.0") return;
    try {
      if (navigator.clipboard?.writeText) await navigator.clipboard.writeText(value);
      setCopied(key);
      if (copiedTimer.current) window.clearTimeout(copiedTimer.current);
      copiedTimer.current = window.setTimeout(() => setCopied(null), 1200);
    } catch {
      // ignore
    }
  }

  const copyTitle = tr("点击复制", "Click to copy");

  return (
    <section class="dash-card dash-network-card" aria-label={tr("网络", "Network")}>
      <div class="network-strip">
        <button type="button" class="network-item" title={copyTitle} disabled={!ethernet?.ip || ethernet.ip === "0.0.0.0"} onClick={() => void copyText("ethernet", ethernet?.ip)}>
          <span class={`network-dot ${ethernet?.link ? "is-up" : "is-down"}`} aria-hidden="true" />
          <span class="network-label">{tr("以太网", "ETH")}</span>
          <span class={`network-value ${copied === "ethernet" ? "is-copied" : ""}`}>{copied === "ethernet" ? tr("已复制", "Copied") : ethernet?.ip || "—"}</span>
        </button>

        {sta?.enabled && (
          <button
            type="button"
            class="network-item"
            title={sta.ssid ? `${sta.ssid} · ${copyTitle}` : copyTitle}
            disabled={!sta.connected || sta.ip === "0.0.0.0"}
            onClick={() => void copyText("sta", sta.ip)}
          >
            <span class={`network-dot ${sta.connected ? "is-up" : "is-down"}`} aria-hidden="true" />
            <span class="network-label">Wi-Fi</span>
            <span class={`network-value ${copied === "sta" ? "is-copied" : ""}`}>
              {copied === "sta" ? tr("已复制", "Copied") : sta.connected && sta.ip !== "0.0.0.0" ? sta.ip : (sta.ssid || tr("连接中", "Connecting"))}
            </span>
          </button>
        )}

        {ap?.started ? (
          <button type="button" class="network-item" title={ap.ssid ? `SSID ${ap.ssid} · ${copyTitle}` : copyTitle} onClick={() => void copyText("ap", ap.ip)}>
            <span class="network-dot is-up" aria-hidden="true" />
            <span class="network-label">AP</span>
            <span class={`network-value ${copied === "ap" ? "is-copied" : ""}`}>{copied === "ap" ? tr("已复制", "Copied") : ap.ip}</span>
          </button>
        ) : (
          <span class="network-item is-off">
            <span class="network-dot is-down" aria-hidden="true" />
            <span class="network-label">AP</span>
            <span class="network-value is-off">{tr("已关闭", "Off")}</span>
          </span>
        )}

        <button type="button" class="network-item network-mdns" title={copyTitle} disabled={!network?.mdns} onClick={() => void copyText("mdns", network?.mdns)}>
          <span class="network-label">mDNS</span>
          <span class={`network-value ${copied === "mdns" ? "is-copied" : ""}`}>{copied === "mdns" ? tr("已复制", "Copied") : network?.mdns || "—"}</span>
        </button>
      </div>
    </section>
  );
}

function PowerCard(props: {
  ports: PortState[];
  wsOnline: boolean;
  wsPower: PowerStatus | null;
  onPowerOffAll: () => Promise<void>;
}) {
  const [power, setPower] = useState<PowerStatus>({ ready: false });
  const [history, setHistory] = useState<number[]>([]);
  const [cutBusy, setCutBusy] = useState(false);

  useEffect(() => {
    if (!props.wsPower) return;
    setPower(props.wsPower);
    setHistory((previous) => [...previous.slice(-59), Number(props.wsPower?.current_ua || 0) / 1000]);
  }, [props.wsPower]);

  useEffect(() => {
    let active = true;
    const load = () =>
      request<PowerStatus>("/api/v1/power")
        .then((next) => {
          if (!active) return;
          setPower(next);
          setHistory((previous) => [...previous.slice(-59), Number(next.current_ua || 0) / 1000]);
        })
        .catch(() => undefined);
    load();
    if (props.wsOnline) return () => { active = false; };
    const timer = window.setInterval(load, 2000);
    return () => { active = false; window.clearInterval(timer); };
  }, [props.wsOnline]);

  const powered = props.ports.filter((port) => port.power).length;
  const powerUw = Number(power.power_uw ?? 0);
  const powerValue = powerUw >= 1_000_000 ? (powerUw / 1_000_000).toFixed(2) : (powerUw / 1000).toFixed(0);
  const powerUnit = powerUw >= 1_000_000 ? "W" : "mW";

  async function cutAllPower() {
    setCutBusy(true);
    try {
      await props.onPowerOffAll();
    } finally {
      setCutBusy(false);
    }
  }

  return (
    <section class="dash-card dash-power-card" aria-label={tr("电源与测量", "Power & measurement")}>
      <header class="dash-card-head">
        <h3>{tr("电源", "Power")}</h3>
        <div class="dash-power-head-actions">
          <span class="dash-power-count">{tr(`${powered}/16 路已供电`, `${powered}/16 powered`)}</span>
          {powered > 0 && (
            <button type="button" class="hub-btn small danger" disabled={cutBusy} onClick={() => void cutAllPower()}>
              {cutBusy ? tr("断电中…", "Cutting…") : tr("全部断电", "All 5V off")}
            </button>
          )}
        </div>
      </header>

      <div class="dash-power-top">
        <div class="dash-power-metrics">
          <PowerMetric label={tr("母线电压", "Bus voltage")} value={((power.bus_mv ?? 0) / 1000).toFixed(2)} unit="V" />
          <PowerMetric label={tr("总电流", "Total current")} value={((power.current_ua ?? 0) / 1000).toFixed(2)} unit="mA" />
          <PowerMetric label={tr("功率", "Power")} value={powerValue} unit={powerUnit} />
        </div>
        <div class="dash-spark-panel">
          <span class="dash-spark-label">{tr("最近 60 秒", "Last 60 s")}</span>
          <Sparkline values={history} />
        </div>
      </div>
    </section>
  );
}

function PowerMetric(props: { label: string; value: string; unit: string }) {
  return <div class="dash-power-metric"><span>{props.label}</span><strong>{props.value}<small>{props.unit}</small></strong></div>;
}

function Sparkline(props: { values: number[] }) {
  const values = props.values.length > 1 ? props.values : [0, 0];
  const min = Math.min(0, ...values);
  const max = Math.max(...values, 0.001);
  const span = max - min || 1;
  const line = values.map((value, index) => `${index ? "L" : "M"}${(index / (values.length - 1)) * 100} ${28 - ((value - min) / span) * 24}`).join(" ");
  return (
    <svg class="dash-sparkline" viewBox="0 0 100 32" preserveAspectRatio="none" aria-label={tr("电流趋势", "Current trend")}>
      <path class="dash-spark-area" d={`${line} L100 32 L0 32 Z`} />
      <path class="dash-spark-line" d={line} />
    </svg>
  );
}

function SettingsDialog(props: {
  info: SystemInfo | null;
  config: HubConfig | null;
  apiToken: string;
  onApiTokenChange: (token: string) => void;
  onClose: () => void;
  onChanged: () => Promise<void>;
  onAuthRequired: () => void;
}) {
  const apTransport = props.info?.network?.transports.find((t) => t.name === "wifi_ap");
  const staTransport = props.info?.network?.transports.find((t) => t.name === "wifi_sta");
  const ethTransport = props.info?.network?.transports.find((t) => t.name === "ethernet");

  const [apEnabled, setApEnabled] = useState(props.config?.ap_enabled ?? true);
  const [apSsid, setApSsid] = useState(props.config?.ap_ssid || "");
  const [apSecureMode, setApSecureMode] = useState(Boolean(props.config?.ap_password_set));
  const [apPassword, setApPassword] = useState("");
  const [apChannel, setApChannel] = useState(props.config?.ap_channel || 6);

  const [staEnabled, setStaEnabled] = useState(Boolean(props.config?.sta_enabled));
  const [staSsid, setStaSsid] = useState(props.config?.sta_ssid || "");
  const [staPassword, setStaPassword] = useState("");
  const [scanList, setScanList] = useState<WifiScanItem[]>([]);
  const [scanning, setScanning] = useState(false);
  const [wifiBusy, setWifiBusy] = useState(false);

  const [openPortApi, setOpenPortApi] = useState(Boolean(props.config?.open_port_api));
  const [tokenBusy, setTokenBusy] = useState(false);
  const [tokenCopied, setTokenCopied] = useState(false);

  const [currentPassword, setCurrentPassword] = useState("");
  const [newPassword, setNewPassword] = useState("");
  const [passwordBusy, setPasswordBusy] = useState(false);

  const [confirm, setConfirm] = useState(false);
  const [maintenanceBusy, setMaintenanceBusy] = useState(false);
  const [otaProgress, setOtaProgress] = useState(0);
  const [otaState, setOtaState] = useState("");
  const [notice, setNotice] = useState<{ tone: "ok" | "error"; text: string } | null>(null);

  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === "Escape") props.onClose();
    };
    window.addEventListener("keydown", onKeyDown);
    if (!props.apiToken) {
      request<{ api_token: string; open_port_api: boolean }>("/api/v1/auth/token")
        .then((res) => {
          props.onApiTokenChange(res.api_token || "");
          setOpenPortApi(Boolean(res.open_port_api));
        })
        .catch(() => undefined);
    }
    return () => window.removeEventListener("keydown", onKeyDown);
  }, []);

  function reportError(reason: unknown) {
    const err = reason as Error & { status?: number };
    if (err.status === 401) props.onAuthRequired();
    setNotice({ tone: "error", text: err.message || tr("请求失败", "Request failed") });
  }

  async function scanWifi() {
    setScanning(true);
    setNotice(null);
    try {
      const res = await request<{ networks: WifiScanItem[] }>("/api/v1/network/scan", { method: "POST", body: "{}" });
      setScanList(res.networks || []);
      if (!res.networks?.length) {
        setNotice({ tone: "ok", text: tr("未扫描到周边 2.4GHz Wi-Fi 热点", "No nearby Wi-Fi networks found") });
      }
    } catch (reason) {
      reportError(reason);
    } finally {
      setScanning(false);
    }
  }

  async function saveWifi(event: Event) {
    event.preventDefault();
    const visitingViaAp = location.hostname === "192.168.4.1";
    const hasOtherLan = Boolean((ethTransport?.link && ethTransport.ip !== "0.0.0.0") || (staEnabled && staSsid.trim()));
    if (!apEnabled && (visitingViaAp || !hasOtherLan)) {
      const ok = window.confirm(
        tr(
          "注意：关闭 Wi-Fi AP 后热点将立即停止！若以太网或路由器 Wi-Fi 未连通，需插网线才能再次访问。确认关闭 AP 吗？",
          "Disabling Wi-Fi AP will immediately disconnect wireless clients. Make sure Ethernet or Wi-Fi STA is reachable. Continue?",
        ),
      );
      if (!ok) return;
    }

    const payload: Record<string, unknown> = {
      ap_enabled: apEnabled,
      ap_ssid: apSsid.trim(),
      ap_channel: Math.min(13, Math.max(1, Number(apChannel) || 6)),
      sta_enabled: staEnabled,
      sta_ssid: staSsid.trim(),
    };
    if (!apSecureMode) {
      payload.ap_password = "";
    } else if (apPassword.length > 0) {
      if (apPassword.length < 8) {
        setNotice({ tone: "error", text: tr("AP 加密密码至少需要 8 位", "AP password must be at least 8 characters") });
        return;
      }
      payload.ap_password = apPassword;
    } else if (!props.config?.ap_password_set) {
      setNotice({ tone: "error", text: tr("请填写至少 8 位的新 AP 密码，或切回开放免密", "Enter an 8+ char AP password or choose Open AP") });
      return;
    }

    if (staPassword.length > 0) {
      payload.sta_password = staPassword;
    }

    setWifiBusy(true);
    setNotice(null);
    try {
      await request("/api/v1/network", { method: "PUT", body: JSON.stringify(payload) });
      setApPassword("");
      setStaPassword("");
      await props.onChanged();
      setNotice({ tone: "ok", text: tr("无线网络设置已立即生效并保存。", "Wi-Fi settings applied immediately.") });
    } catch (reason) {
      reportError(reason);
    } finally {
      setWifiBusy(false);
    }
  }

  async function toggleOpenPortApi(next: boolean) {
    setTokenBusy(true);
    setNotice(null);
    try {
      const res = await request<{ api_token: string; open_port_api: boolean }>("/api/v1/auth/token", {
        method: "POST",
        body: JSON.stringify({ rotate: false, open_port_api: next }),
      });
      setOpenPortApi(res.open_port_api);
      props.onApiTokenChange(res.api_token);
      await props.onChanged();
      setNotice({ tone: "ok", text: next ? tr("已开启局域网端口 HTTP 免鉴权访问", "LAN open port API enabled") : tr("已恢复端口 HTTP Token 鉴权保护", "Port API token requirement enabled") });
    } catch (reason) {
      reportError(reason);
    } finally {
      setTokenBusy(false);
    }
  }

  async function rotateApiToken() {
    setTokenBusy(true);
    setNotice(null);
    try {
      const res = await request<{ api_token: string; open_port_api: boolean }>("/api/v1/auth/token", {
        method: "POST",
        body: JSON.stringify({ rotate: true }),
      });
      props.onApiTokenChange(res.api_token);
      setNotice({ tone: "ok", text: tr("持久 API Token 已重新生成（旧 Token 已失效）", "Persistent API token rotated") });
    } catch (reason) {
      reportError(reason);
    } finally {
      setTokenBusy(false);
    }
  }

  async function savePassword(event: Event) {
    event.preventDefault();
    if (newPassword.length < 6) {
      setNotice({ tone: "error", text: tr("新密码至少需要 6 位。", "New password must be 6+ characters.") });
      return;
    }
    setPasswordBusy(true);
    setNotice(null);
    try {
      const result = await request<{ token: string }>("/api/v1/auth/change", {
        method: "POST",
        body: JSON.stringify({ current: currentPassword, password: newPassword }),
      });
      setToken(result.token);
      setCurrentPassword("");
      setNewPassword("");
      await props.onChanged();
      setNotice({ tone: "ok", text: tr("管理密码已更新。", "Admin password updated.") });
    } catch (reason) {
      reportError(reason);
    } finally {
      setPasswordBusy(false);
    }
  }

  async function exportConfig() {
    const data = await request<{ config: unknown }>("/api/v1/config/export");
    const blob = new Blob([JSON.stringify(data.config, null, 2)], { type: "application/json" });
    const url = URL.createObjectURL(blob);
    const link = document.createElement("a");
    link.href = url;
    link.download = `stamp4x-hub-${props.info?.network.mac.replaceAll(":", "") || "config"}.json`;
    link.click();
    URL.revokeObjectURL(url);
  }

  async function reboot() {
    setMaintenanceBusy(true);
    setNotice(null);
    try {
      await request("/api/v1/system/reboot", { method: "POST", body: JSON.stringify({ confirm: "yes" }) });
      setNotice({ tone: "ok", text: tr("重启指令已发送。", "Reboot requested.") });
    } catch (reason) {
      reportError(reason);
    } finally {
      setMaintenanceBusy(false);
    }
  }

  async function factoryReset() {
    setMaintenanceBusy(true);
    setNotice(null);
    try {
      await request("/api/v1/system/factory-reset", { method: "POST", body: JSON.stringify({ confirm: "yes" }) });
      setNotice({ tone: "ok", text: tr("恢复出厂指令已发送。", "Factory reset requested.") });
    } catch (reason) {
      reportError(reason);
    } finally {
      setMaintenanceBusy(false);
    }
  }

  function uploadOta(file: File) {
    setOtaProgress(0);
    setOtaState(tr("上传中", "Uploading"));
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/api/v1/system/ota?confirm=yes");
    const token = getToken();
    if (token) xhr.setRequestHeader("Authorization", `Bearer ${token}`);
    xhr.upload.onprogress = (event) => {
      if (event.lengthComputable) setOtaProgress(Math.round((event.loaded / event.total) * 100));
    };
    xhr.onload = () => {
      if (xhr.status === 401) props.onAuthRequired();
      const ok = xhr.status >= 200 && xhr.status < 300;
      setOtaState(ok ? tr("OTA 完成，设备即将重启", "OTA complete. Restarting...") : tr(`OTA 失败：HTTP ${xhr.status}`, `OTA failed: HTTP ${xhr.status}`));
    };
    xhr.onerror = () => setOtaState(tr("OTA 失败：网络错误", "OTA failed: network error"));
    xhr.send(file);
  }

  return (
    <div class="settings-modal" onClick={(event) => { if (event.currentTarget === event.target) props.onClose(); }}>
      <div class="settings-dialog" role="dialog" aria-modal="true" aria-labelledby="settings-title">
        <header class="settings-head">
          <h2 id="settings-title">{tr("系统设置", "System Settings")}</h2>
        </header>

        {/* Wi-Fi AP & STA Settings */}
        <form class="settings-section settings-form" onSubmit={(e) => void saveWifi(e)}>
          <div class="wifi-sub-header">
            <h3>{tr("Wi-Fi 无线网络（AP 热点 & 连接路由器）", "Wi-Fi (SoftAP & Router STA)")}</h3>
            <small class="mono">{props.info?.network?.coprocessor || ""}</small>
          </div>

          {/* STA block */}
          <div class="wifi-card-box">
            <div class="wifi-box-head">
              <div>
                <b>{tr("连接外部 Wi-Fi 路由器 (STA)", "Connect to Wi-Fi Router (STA)")}</b>
                <small>
                  {staTransport?.connected
                    ? tr(`已连接 ${staTransport.ssid} · IP ${staTransport.ip}`, `Connected to ${staTransport.ssid} · ${staTransport.ip}`)
                    : staTransport?.error || tr("连接局域网路由器获取无线访问 IP", "Join an existing Wi-Fi network")}
                </small>
              </div>
              <label class="port-power">
                <span>{staEnabled ? "ON" : "OFF"}</span>
                <input type="checkbox" checked={staEnabled} onChange={(e) => setStaEnabled(e.currentTarget.checked)} />
                <i class="port-power-track" aria-hidden="true" />
              </label>
            </div>
            {staEnabled && (
              <>
                <div class="settings-grid">
                  <label class="hub-field">
                    <span>Wi-Fi SSID</span>
                    <input class="hub-control" placeholder={tr("输入或扫描选择 Wi-Fi", "Enter or scan SSID")} value={staSsid} onInput={(e) => setStaSsid(e.currentTarget.value)} />
                  </label>
                  <label class="hub-field">
                    <span>{props.config?.sta_password_set ? tr("Wi-Fi 密码（留空保持已保存密码）", "Password (blank keeps saved)") : tr("Wi-Fi 密码", "Wi-Fi Password")}</span>
                    <input class="hub-control" type="password" placeholder={props.config?.sta_password_set ? "••••••••" : tr("无密码可留空", "Blank if open")} value={staPassword} onInput={(e) => setStaPassword(e.currentTarget.value)} />
                  </label>
                </div>
                <div class="wifi-scan-bar">
                  <button type="button" class="hub-btn small" disabled={scanning} onClick={() => void scanWifi()}>
                    {scanning ? tr("扫描中…", "Scanning…") : tr("扫描周边 Wi-Fi", "Scan Wi-Fi")}
                  </button>
                  {scanList.length > 0 && (
                    <div class="wifi-scan-chips">
                      {scanList.map((net) => (
                        <button key={net.ssid} type="button" class="hub-btn tiny" onClick={() => setStaSsid(net.ssid)}>
                          {net.secure ? "🔒 " : ""}{net.ssid} <small class="mono">({net.rssi}dBm)</small>
                        </button>
                      ))}
                    </div>
                  )}
                </div>
              </>
            )}
          </div>

          {/* AP block */}
          <div class="wifi-card-box">
            <div class="wifi-box-head">
              <div>
                <b>{tr("设备自建热点 (Wi-Fi AP)", "Device Hotspot (SoftAP)")}</b>
                <small>{apTransport?.started ? `192.168.4.1 · ${apTransport.ssid}` : tr("热点已关闭", "Hotspot disabled")}</small>
              </div>
              <label class="port-power">
                <span>{apEnabled ? "ON" : "OFF"}</span>
                <input type="checkbox" checked={apEnabled} onChange={(e) => setApEnabled(e.currentTarget.checked)} />
                <i class="port-power-track" aria-hidden="true" />
              </label>
            </div>
            {apEnabled && (
              <div class="settings-grid">
                <label class="hub-field">
                  <span>{tr("热点名称 SSID（留空使用出厂默认）", "AP SSID (blank for default)")}</span>
                  <input class="hub-control" placeholder={apTransport?.default_ssid || "M5-P4X-Hub-XXXX"} value={apSsid} onInput={(e) => setApSsid(e.currentTarget.value)} />
                </label>
                <label class="hub-field">
                  <span>{tr("信道 (1–13，连路由器时自动跟随)", "Channel (1–13)")}</span>
                  <input class="hub-control" type="number" min="1" max="13" value={apChannel} onInput={(e) => setApChannel(Number(e.currentTarget.value))} />
                </label>
                <label class="hub-field">
                  <span>{tr("热点加密方式", "AP Security")}</span>
                  <select class="hub-control" value={apSecureMode ? "wpa2" : "open"} onChange={(e) => setApSecureMode(e.currentTarget.value === "wpa2")}>
                    <option value="open">{tr("开放免密（由 Web 管理密码保护）", "Open (Protected by admin login)")}</option>
                    <option value="wpa2">WPA2-PSK {tr("密码加密", "Encrypted")}</option>
                  </select>
                </label>
                {apSecureMode && (
                  <label class="hub-field">
                    <span>{props.config?.ap_password_set ? tr("AP 密码（8–63 位，留空不修改）", "AP Password (8–63 chars)") : tr("AP 密码（至少 8 位）", "AP Password (8+ chars)")}</span>
                    <input class="hub-control" type="password" placeholder={props.config?.ap_password_set ? "••••••••" : tr("至少 8 位字符", "8+ characters")} value={apPassword} onInput={(e) => setApPassword(e.currentTarget.value)} />
                  </label>
                )}
              </div>
            )}
          </div>

          <div class="settings-action-row settings-action-end">
            <button type="submit" class="hub-btn primary" disabled={wifiBusy}>
              {wifiBusy ? tr("正在应用…", "Applying…") : tr("保存并立即应用无线设置", "Save & Apply Wi-Fi")}
            </button>
          </div>
        </form>

        {/* External HTTP API Token & Open Port API */}
        <section class="settings-section settings-form">
          <h3>{tr("外部 HTTP 控制与持久 API Token", "External HTTP Control & API Token")}</h3>
          <div class="token-row">
            <input class="hub-control mono" readOnly value={props.apiToken || "—"} />
            <button
              type="button"
              class="hub-btn small"
              disabled={!props.apiToken}
              onClick={() => {
                if (props.apiToken) {
                  void navigator.clipboard?.writeText(props.apiToken);
                  setTokenCopied(true);
                  window.setTimeout(() => setTokenCopied(false), 1200);
                }
              }}
            >
              {tokenCopied ? tr("已复制", "Copied") : tr("复制 Token", "Copy")}
            </button>
            <button type="button" class="hub-btn small" disabled={tokenBusy} onClick={() => void rotateApiToken()}>
              {tr("重置", "Rotate")}
            </button>
          </div>
          <label class="settings-confirm" style={{ marginBottom: 0 }}>
            <input type="checkbox" checked={openPortApi} disabled={tokenBusy} onChange={(e) => void toggleOpenPortApi(e.currentTarget.checked)} />
            <span>{tr("允许局域网免鉴权直接通过 HTTP 读写/控制 16 路端口（系统设置与 OTA 仍强制鉴权）", "Allow unauthenticated LAN HTTP access for port read/control APIs")}</span>
          </label>
        </section>

        {/* Admin Password */}
        <section class="settings-section">
          <h3>{tr("管理密码", "Admin password")}</h3>
          {props.info?.password_default && (
            <p class="settings-default-warn">{tr("当前仍在使用出厂默认密码 12345678，建议尽快修改。", "Factory default password 12345678 is still active.")}</p>
          )}
          <form class="settings-form" onSubmit={(e) => void savePassword(e)}>
            <div class="settings-grid">
              <label class="hub-field"><span>{tr("当前密码", "Current password")}</span><input class="hub-control" type="password" autocomplete="current-password" value={currentPassword} onInput={(e) => setCurrentPassword(e.currentTarget.value)} /></label>
              <label class="hub-field"><span>{tr("新密码（至少 6 位）", "New password (6+ chars)")}</span><input class="hub-control" type="password" autocomplete="new-password" value={newPassword} onInput={(e) => setNewPassword(e.currentTarget.value)} /></label>
            </div>
            <div class="settings-action-row settings-action-end">
              <button class="hub-btn primary" type="submit" disabled={passwordBusy}>{passwordBusy ? tr("保存中…", "Saving…") : tr("修改管理密码", "Save password")}</button>
            </div>
          </form>
        </section>

        {/* Backup & Device Info */}
        <section class="settings-section">
          <h3>{tr("配置备份与设备信息", "Backup & Device Info")}</h3>
          <dl class="settings-info" style={{ marginBottom: "0.75rem" }}>
            <div><dt>{tr("固件版本", "Firmware")}</dt><dd>{props.info?.firmware || "—"}</dd></div>
            <div><dt>ESP-IDF</dt><dd>{props.info?.idf || "—"}</dd></div>
            <div><dt>IOE / PM1</dt><dd class="mono">{props.info ? `0x${props.info.ioe_version.toString(16).padStart(2, "0")} / HW 0x${props.info.pmic_hw.toString(16)} · FW 0x${props.info.pmic_fw.toString(16)}` : "—"}</dd></div>
            <div><dt>{tr("可用内存", "Free memory")}</dt><dd>{props.info ? `${Math.round(props.info.heap_free / 1024)} KB` : "—"}</dd></div>
          </dl>
          <div class="settings-button-row">
            <button class="hub-btn" type="button" onClick={() => exportConfig().catch(reportError)}>{tr("导出配置 JSON", "Export config")}</button>
            <label class="hub-btn">
              {tr("导入配置 JSON", "Import config")}
              <input
                type="file"
                accept="application/json"
                hidden
                onChange={async (event) => {
                  const input = event.currentTarget;
                  const file = input.files?.[0];
                  if (!file) return;
                  setNotice(null);
                  try {
                    await request("/api/v1/config/import", { method: "POST", body: JSON.stringify({ text: await file.text() }) });
                    await props.onChanged();
                    setNotice({ tone: "ok", text: tr("配置已导入并立即生效。", "Configuration imported and applied.") });
                  } catch (reason) {
                    reportError(reason);
                  } finally {
                    input.value = "";
                  }
                }}
              />
            </label>
          </div>
        </section>

        {/* Maintenance */}
        <section class="settings-section settings-maintenance">
          <h3>{tr("维护操作", "Maintenance")}</h3>
          <label class="settings-confirm"><input type="checkbox" checked={confirm} onChange={(e) => setConfirm(e.currentTarget.checked)} /> <span>{tr("我会保持供电并确认操作", "I'll keep power on and confirm this action")}</span></label>
          <div class="settings-button-row">
            <button class="hub-btn" type="button" disabled={!confirm || maintenanceBusy} onClick={() => void reboot()}>{tr("重启设备", "Reboot")}</button>
            <label class={`hub-btn ${confirm ? "primary" : "is-disabled"}`}>
              {tr("OTA 固件升级", "OTA Firmware")}
              <input
                type="file"
                accept=".bin,application/octet-stream"
                hidden
                disabled={!confirm}
                onChange={(event) => {
                  const input = event.currentTarget;
                  const file = input.files?.[0];
                  if (file) uploadOta(file);
                  input.value = "";
                }}
              />
            </label>
            <button class="hub-btn danger" type="button" disabled={!confirm || maintenanceBusy} onClick={() => void factoryReset()}>{tr("恢复出厂", "Factory reset")}</button>
          </div>
          {otaState && (
            <div class="settings-progress">
              <div><span>{otaState}</span><b>{otaProgress}%</b></div>
              <i style={{ transform: `scaleX(${otaProgress / 100})` }} />
            </div>
          )}
        </section>

        {notice && <div class={`settings-notice ${notice.tone}`} role="status">{notice.text}</div>}

        <button type="button" class="settings-close" aria-label={tr("关闭设置", "Close settings")} onClick={props.onClose}>×</button>
      </div>
    </div>
  );
}
