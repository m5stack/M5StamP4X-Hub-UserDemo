import { useEffect, useRef, useState } from "preact/hooks";
import { chainImage } from "./device_images";
import { tr } from "./i18n";

type ChainDevice = Record<string, unknown>;
type ChainEvent = {
  ts_ms?: number;
  key?: string;
  value?: unknown;
  raw?: unknown;
  kind?: string;
  detail?: string;
};

const EVENT_TYPES = new Set([1, 3, 4, 7, 8, 9, 10, 15, 16, 17]);
const DISPLAY_TYPES = new Set([13, 14]);
const DISPLAY_SCROLL_MAX_LENGTH = 32;

interface DisplayScrollState {
  text: string;
  dir: number;
  mode: number;
  intervalMs: number;
  color: number;
  running: boolean;
}

interface ChainDisplayState {
  mode: number;
  brightness: number;
  rotation: number;
  pixels: number[];
  scroll: DisplayScrollState;
}

interface DisplayPatch {
  mode?: number;
  brightness?: number;
  rotation?: number;
  pixels?: number[];
  scroll?: Partial<DisplayScrollState>;
}

function recordValue(value: unknown): Record<string, unknown> | undefined {
  return value && typeof value === "object" && !Array.isArray(value) ? value as Record<string, unknown> : undefined;
}

function clampInteger(value: unknown, min: number, max: number): number | undefined {
  const number = numberValue(value);
  if (number === undefined) return undefined;
  return Math.max(min, Math.min(max, Math.round(number)));
}

function rgb565ToHex(pixel: number): string {
  const value = Math.max(0, Math.min(0xffff, Math.round(pixel)));
  const r = Math.round((((value >> 11) & 0x1f) * 255) / 31);
  const g = Math.round((((value >> 5) & 0x3f) * 255) / 63);
  const b = Math.round(((value & 0x1f) * 255) / 31);
  return `#${[r, g, b].map((channel) => channel.toString(16).padStart(2, "0")).join("")}`;
}

function hexToRgb565(color: string): number {
  const value = Number.parseInt(color.slice(1), 16);
  if (!Number.isFinite(value)) return 0;
  const r = (value >> 16) & 0xff;
  const g = (value >> 8) & 0xff;
  const b = value & 0xff;
  return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

function displayPatchFromResponse(response: unknown, mono: boolean): DisplayPatch | undefined {
  const envelope = recordValue(response);
  const source = recordValue(envelope?.display) || envelope;
  if (!source) return undefined;
  const hasDisplayField = ["mode", "brightness", "rotation", "pixels", "scroll"].some((key) => key in source);
  if (!hasDisplayField) return undefined;

  const patch: DisplayPatch = {};
  const mode = clampInteger(source.mode, 0, 1);
  const brightness = clampInteger(source.brightness, 0, mono ? 7 : 100);
  const rotation = clampInteger(source.rotation, 0, 3);
  if (mode !== undefined) patch.mode = mode;
  if (brightness !== undefined) patch.brightness = brightness;
  if (rotation !== undefined) patch.rotation = rotation;

  if (Array.isArray(source.pixels) && source.pixels.length === 64) {
    patch.pixels = source.pixels.map((pixel) => {
      const value = clampInteger(pixel, 0, mono ? 1 : 0xffff) ?? 0;
      return mono ? (value ? 1 : 0) : value;
    });
  }

  const scroll = recordValue(source.scroll);
  if (scroll) {
    const next: Partial<DisplayScrollState> = {};
    if (typeof scroll.text === "string") next.text = scroll.text.slice(0, DISPLAY_SCROLL_MAX_LENGTH);
    const dir = clampInteger(scroll.dir, 0, 3);
    const scrollMode = clampInteger(scroll.mode, 0, 2);
    const intervalMs = clampInteger(scroll.interval_ms, 0, 65535);
    const color = clampInteger(scroll.color, 0, 0xffff);
    if (dir !== undefined) next.dir = dir;
    if (scrollMode !== undefined) next.mode = scrollMode;
    if (intervalMs !== undefined) next.intervalMs = intervalMs;
    if (color !== undefined) next.color = color;
    if (typeof scroll.running === "boolean") next.running = scroll.running;
    patch.scroll = next;
  }
  return patch;
}

function defaultDisplayState(mono: boolean): ChainDisplayState {
  return {
    mode: 0,
    brightness: mono ? 3 : 50,
    rotation: 0,
    pixels: Array(64).fill(0),
    scroll: {
      text: "",
      dir: 0,
      mode: 1,
      intervalMs: 100,
      color: mono ? 1 : hexToRgb565("#087ac1"),
      running: false,
    },
  };
}

function mergeDisplayState(current: ChainDisplayState, patch: DisplayPatch): ChainDisplayState {
  return {
    ...current,
    ...patch,
    pixels: patch.pixels ? [...patch.pixels] : current.pixels,
    scroll: patch.scroll ? { ...current.scroll, ...patch.scroll } : current.scroll,
  };
}

function numberValue(value: unknown): number | undefined {
  const number = typeof value === "number" ? value : Number(value);
  return Number.isFinite(number) ? number : undefined;
}

function formatNumber(value: unknown, digits = 2): string {
  const number = numberValue(value);
  if (number === undefined) return "—";
  return number.toFixed(digits).replace(/\.0+$/, "").replace(/(\.\d*?)0+$/, "$1");
}

function hasValue(value: unknown): boolean {
  return value !== undefined && value !== null && value !== "";
}

function directionText(value: unknown): string {
  const number = numberValue(value);
  if (number === 1) return "BA";
  if (number === 0) return "AB";
  return "—";
}

function onOffText(value: unknown): string {
  return Number(value) ? tr("开", "On") : tr("关", "Off");
}

interface ReadingSpec {
  key: string;
  label: string;
  unit?: string;
  meterMax?: number;
  kind?: "direction" | "button" | "presence" | "switch" | "buzzer";
  decimals?: number;
}

interface ChainInspectorProps {
  devices: ChainDevice[];
  nowMs?: number;
  ready?: boolean;
  busy: boolean;
  onAction: (payload: Record<string, unknown>) => Promise<unknown>;
}

interface ChainParamOption {
  index: number;
  label: string;
}

interface ChainParam {
  key: string;
  label?: string;
  unit?: string;
  options?: string;
  min?: number;
  max?: number;
  value?: number | string | boolean;
  error?: string;
}

function chainParamsFromResponse(response: unknown): ChainParam[] | undefined {
  if (Array.isArray(response)) return response.filter((item): item is ChainParam => Boolean(item && typeof item === "object" && "key" in item));
  if (response && typeof response === "object" && Array.isArray((response as { params?: unknown }).params)) {
    return (response as { params: unknown[] }).params.filter((item): item is ChainParam => Boolean(item && typeof item === "object" && "key" in item));
  }
  return undefined;
}

function chainResponseError(response: unknown): string {
  if (response && typeof response === "object") {
    const item = response as { ok?: unknown; error?: unknown };
    if (item.ok === false || item.error) return String(item.error || tr("保存失败", "Save failed"));
  }
  return "";
}

function paramOptions(options: string | undefined): { bits: boolean; items: ChainParamOption[] } {
  const text = options || "";
  const bits = text.startsWith("bits:");
  const items = (bits ? text.slice(5) : text)
    .split("|")
    .map((label, index) => ({ index, label: label.trim() }))
    .filter((item) => item.label !== "");
  return { bits, items };
}

function ChainParamRow(props: {
  param: ChainParam;
  busy: boolean;
  saving: boolean;
  error?: string;
  onCommit: (value: number) => void;
}) {
  const { items, bits } = paramOptions(props.param.options);
  const [draft, setDraft] = useState(String(props.param.value ?? ""));
  const error = props.error || props.param.error || "";

  useEffect(() => {
    setDraft(String(props.param.value ?? ""));
  }, [props.param.value]);

  function commitNumber() {
    const number = Number(draft);
    if (!Number.isFinite(number)) return;
    const min = props.param.min === undefined ? number : Number(props.param.min);
    const max = props.param.max === undefined ? number : Number(props.param.max);
    const next = Math.min(max, Math.max(min, number));
    setDraft(String(next));
    if (next !== Number(props.param.value)) props.onCommit(next);
  }

  return (
    <div class={`chain-param-row${error ? " has-error" : ""}`}>
      <span class="chain-param-label">
        {props.param.label || props.param.key}
        {props.param.unit && <small>{props.param.unit}</small>}
      </span>
      <div class="chain-param-control">
        {props.param.options === "color" ? (
          <input
            type="color"
            class="chain-param-color"
            value={`#${Number(props.param.value ?? 0).toString(16).padStart(6, "0").slice(-6)}`}
            disabled={props.busy}
            onChange={(event) => props.onCommit(parseInt(event.currentTarget.value.slice(1), 16))}
          />
        ) : bits ? (
          <div class="chain-param-bits">
            {items.map((item) => {
              const bit = 1 << item.index;
              const value = Number(props.param.value ?? 0);
              const checked = (value & bit) !== 0;
              return (
                <label class="inline-check" key={item.index}>
                  <input
                    type="checkbox"
                    checked={checked}
                    disabled={props.busy}
                    onChange={(event) => props.onCommit(event.currentTarget.checked ? value | bit : value & ~bit)}
                  />
                  <span>{item.label}</span>
                </label>
              );
            })}
          </div>
        ) : items.length > 0 ? (
          <select
            class="hub-control"
            value={String(props.param.value ?? 0)}
            disabled={props.busy}
            onChange={(event) => props.onCommit(Number(event.currentTarget.value))}
          >
            {items.map((item) => <option key={item.index} value={item.index}>{item.label}</option>)}
          </select>
        ) : (
          <input
            class="hub-control mono"
            type="number"
            min={props.param.min}
            max={props.param.max}
            value={draft}
            disabled={props.busy}
            onInput={(event) => setDraft(event.currentTarget.value)}
            onBlur={commitNumber}
            onKeyDown={(event) => {
              if (event.key === "Enter") {
                event.preventDefault();
                event.currentTarget.blur();
              }
            }}
          />
        )}
        {props.saving && <small class="chain-param-saving">{tr("保存中…", "Saving…")}</small>}
      </div>
      {error && <small class="chain-param-error">{error}</small>}
    </div>
  );
}

function ChainDisplayEditor(props: {
  index: number;
  type: number;
  online: boolean;
  busy: boolean;
  onAction: (payload: Record<string, unknown>) => Promise<unknown>;
}) {
  const mono = props.type === 13;
  const [display, setDisplay] = useState<ChainDisplayState>(() => defaultDisplayState(mono));
  const [loading, setLoading] = useState(false);
  const [actionBusy, setActionBusy] = useState(false);
  const [error, setError] = useState("");
  const [paintColor, setPaintColor] = useState("#087ac1");
  const readSeq = useRef(0);
  const disabled = props.busy || actionBusy || loading || !props.online;

  useEffect(() => {
    setError("");
    setDisplay(defaultDisplayState(mono));
    if (props.online) void readDisplay();
  }, [props.index, props.online, mono]);

  async function readDisplay() {
    const seq = ++readSeq.current;
    setLoading(true);
    setError("");
    try {
      const response = await props.onAction({ action: "display", index: props.index, op: "read" });
      if (seq !== readSeq.current) return;
      const responseError = chainResponseError(response);
      if (responseError) {
        setError(responseError);
        return;
      }
      const patch = displayPatchFromResponse(response, mono);
      if (!patch) {
        setError(tr("读取失败", "Read failed"));
        return;
      }
      setDisplay((current) => mergeDisplayState(defaultDisplayState(mono), patch));
    } catch (reason) {
      if (seq === readSeq.current) setError((reason as Error).message || tr("读取失败", "Read failed"));
    } finally {
      if (seq === readSeq.current) setLoading(false);
    }
  }

  async function perform(payload: Record<string, unknown>): Promise<boolean> {
    if (disabled) return false;
    setActionBusy(true);
    setError("");
    try {
      const response = await props.onAction({ action: "display", index: props.index, ...payload });
      const responseError = chainResponseError(response);
      if (responseError) {
        setError(responseError);
        return false;
      }
      const patch = displayPatchFromResponse(response, mono);
      if (patch) setDisplay((current) => mergeDisplayState(current, patch));
      return true;
    } catch (reason) {
      setError((reason as Error).message || tr("操作失败", "Action failed"));
      return false;
    } finally {
      setActionBusy(false);
    }
  }

  async function changeMode(value: number) {
    if (await perform({ op: "mode", value })) {
      setDisplay((current) => ({ ...current, mode: value }));
    }
  }

  async function changeBrightness(value: number) {
    if (await perform({ op: "brightness", value })) {
      setDisplay((current) => ({ ...current, brightness: value }));
    }
  }

  async function changeRotation(value: number) {
    if (await perform({ op: "rotation", value })) {
      setDisplay((current) => ({ ...current, rotation: value }));
    }
  }

  function updateScroll(patch: Partial<DisplayScrollState>) {
    setDisplay((current) => ({ ...current, scroll: { ...current.scroll, ...patch } }));
  }

  async function startScroll() {
    const scroll = display.scroll;
    const configured = await perform({
      op: "scroll",
      text: scroll.text.slice(0, DISPLAY_SCROLL_MAX_LENGTH),
      dir: scroll.dir,
      mode: scroll.mode,
      interval_ms: scroll.intervalMs,
      color: mono ? 0 : scroll.color,
    });
    if (!configured) return;
    if (await perform({ op: "scroll_state", running: true })) updateScroll({ running: true });
  }

  async function stopScroll() {
    if (await perform({ op: "scroll_state", running: false })) updateScroll({ running: false });
  }

  const paintValue = mono ? 1 : hexToRgb565(paintColor);
  const gradient = !mono && display.scroll.color === 0;

  return (
    <section class="chain-subblock">
      <div class="chain-subhead">
        <span>{tr("显示", "DISPLAY")}</span>
        <button class="hub-btn tiny" type="button" disabled={disabled} onClick={() => void readDisplay()}>
          {loading ? "…" : tr("读取", "Read")}
        </button>
      </div>
      {error && <div class="chain-param-error">{error}</div>}
      <div class="chain-control-row">
        <span class="chain-control-label">{tr("模式", "Mode")}</span>
        <div class="chain-segment chain-display-mode">
          <button type="button" class={display.mode === 0 ? "is-active" : ""} disabled={disabled} onClick={() => void changeMode(0)}>
            {tr("像素", "Pixels")}
          </button>
          <button type="button" class={display.mode === 1 ? "is-active" : ""} disabled={disabled} onClick={() => void changeMode(1)}>
            {tr("滚动文字", "Scroll")}
          </button>
        </div>
        <label class="chain-number-field">
          <span>{tr("亮度", "Brightness")}</span>
          <select class="hub-control" value={display.brightness} disabled={disabled} onChange={(event) => void changeBrightness(Number(event.currentTarget.value))}>
            {Array.from({ length: mono ? 8 : 101 }, (_, value) => (
              <option value={value} key={value}>{value}{mono ? "" : "%"}</option>
            ))}
          </select>
        </label>
        <label class="chain-number-field">
          <span>{tr("方向", "Rotation")}</span>
          <select class="hub-control" value={display.rotation} disabled={disabled} onChange={(event) => void changeRotation(Number(event.currentTarget.value))}>
            {[0, 1, 2, 3].map((value) => <option value={value} key={value}>{value * 90}°</option>)}
          </select>
        </label>
      </div>

      {display.mode === 0 ? (
        <div class="chain-display-editor">
          <div class="chain-display-grid" aria-label={tr("像素矩阵", "Pixel matrix")}>
            {display.pixels.map((pixel, index) => {
              const cellColor = mono ? "#ffd27a" : rgb565ToHex(pixel);
              return (
                <button
                  type="button"
                  class={`chain-display-cell${pixel ? " is-lit" : ""}`}
                  key={index}
                  disabled={disabled}
                  aria-label={tr(`像素 ${Math.floor(index / 8) + 1}-${(index % 8) + 1}`, `Pixel ${Math.floor(index / 8) + 1}-${(index % 8) + 1}`)}
                  style={{ background: pixel ? cellColor : undefined, boxShadow: pixel ? `0 0 7px ${cellColor}` : undefined }}
                  onClick={() => {
                    setDisplay((current) => ({
                      ...current,
                      pixels: current.pixels.map((value, pixelIndex) => pixelIndex === index ? (mono ? (value ? 0 : 1) : paintValue) : value),
                    }));
                  }}
                />
              );
            })}
          </div>
          <div class="chain-display-tools">
            {!mono && (
              <label class="chain-number-field">
                <span>{tr("画笔", "Paint")}</span>
                <input class="hub-control color" type="color" value={paintColor} disabled={disabled} onInput={(event) => setPaintColor(event.currentTarget.value)} />
              </label>
            )}
            <button class="hub-btn small" type="button" disabled={disabled} onClick={() => setDisplay((current) => ({ ...current, pixels: Array(64).fill(paintValue) }))}>
              {tr("填充", "Fill")}
            </button>
            <button class="hub-btn small" type="button" disabled={disabled} onClick={() => setDisplay((current) => ({ ...current, pixels: Array(64).fill(0) }))}>
              {tr("清空", "Clear")}
            </button>
            <button class="hub-btn small primary" type="button" disabled={disabled} onClick={() => void perform({ op: "buffer", pixels: display.pixels })}>
              {tr("应用", "Apply")}
            </button>
          </div>
        </div>
      ) : (
        <div class="chain-display-scroll">
          <label class="chain-display-text">
            <span>{tr("文字", "Text")}</span>
            <input
              class="hub-control"
              type="text"
              maxLength={DISPLAY_SCROLL_MAX_LENGTH}
              value={display.scroll.text}
              disabled={disabled}
              onInput={(event) => updateScroll({ text: event.currentTarget.value })}
            />
            <small>{display.scroll.text.length} / {DISPLAY_SCROLL_MAX_LENGTH}</small>
          </label>
          <div class="chain-control-row">
            <label class="chain-number-field">
              <span>{tr("方向", "Direction")}</span>
              <select class="hub-control" value={display.scroll.dir} disabled={disabled} onChange={(event) => updateScroll({ dir: Number(event.currentTarget.value) })}>
                <option value={0}>{tr("左", "Left")}</option>
                <option value={1}>{tr("右", "Right")}</option>
                <option value={2}>{tr("上", "Up")}</option>
                <option value={3}>{tr("下", "Down")}</option>
              </select>
            </label>
            <label class="chain-number-field">
              <span>{tr("方式", "Mode")}</span>
              <select class="hub-control" value={display.scroll.mode} disabled={disabled} onChange={(event) => updateScroll({ mode: Number(event.currentTarget.value) })}>
                <option value={0}>{tr("单次", "Once")}</option>
                <option value={1}>{tr("循环", "Loop")}</option>
                <option value={2}>{tr("往返", "Bounce")}</option>
              </select>
            </label>
            <label class="chain-number-field">
              <span>{tr("间隔", "Interval")}</span>
              <input
                class="hub-control"
                type="number"
                min="0"
                max="65535"
                value={display.scroll.intervalMs}
                disabled={disabled}
                onInput={(event) => updateScroll({ intervalMs: Math.max(0, Math.min(65535, Number(event.currentTarget.value) || 0)) })}
              />
              <small>{tr("ms", "ms")}</small>
            </label>
            {!mono && (
              <>
                <label class="chain-number-field">
                  <span>{tr("颜色", "Color")}</span>
                  <input
                    class="hub-control color"
                    type="color"
                    value={rgb565ToHex(display.scroll.color)}
                    disabled={disabled || gradient}
                    onInput={(event) => updateScroll({ color: hexToRgb565(event.currentTarget.value) })}
                  />
                </label>
                <label class="inline-check">
                  <input type="checkbox" checked={gradient} disabled={disabled} onChange={(event) => updateScroll({ color: event.currentTarget.checked ? 0 : hexToRgb565(paintColor) })} />
                  <span>{tr("渐变", "Gradient")}</span>
                </label>
              </>
            )}
          </div>
          <div class="chain-control-row">
            <button class="hub-btn small primary" type="button" disabled={disabled || !display.scroll.text.trim()} onClick={() => void startScroll()}>
              {tr("开始", "Start")}
            </button>
            <button class="hub-btn small" type="button" disabled={disabled || !display.scroll.running} onClick={() => void stopScroll()}>
              {tr("停止", "Stop")}
            </button>
            <span class={`chain-buzzer-state${display.scroll.running ? " is-on" : ""}`}>
              {display.scroll.running ? tr("运行中", "Running") : tr("已停止", "Stopped")}
            </span>
          </div>
        </div>
      )}
    </section>
  );
}

function readingSpecs(type: number): ReadingSpec[] {
  switch (type) {
    case 1:
      return [
        { key: "value", label: tr("计数", "Value") },
        { key: "increment", label: tr("增量", "Increment") },
        { key: "button", label: tr("按键", "Button"), kind: "button" },
        { key: "direction", label: tr("方向", "Direction"), kind: "direction" },
      ];
    case 2:
      return [
        { key: "adc", label: "ADC", meterMax: 4095 },
        { key: "percent", label: tr("百分比", "Percent"), unit: "%", meterMax: 100, decimals: 1 },
        { key: "direction", label: tr("方向", "Direction"), kind: "direction" },
      ];
    case 3:
      return [{ key: "button", label: tr("按键", "Button"), kind: "button" }];
    case 4:
      return [
        { key: "x", label: "X", meterMax: 65535 },
        { key: "y", label: "Y", meterMax: 65535 },
        { key: "button", label: tr("按键", "Button"), kind: "button" },
      ];
    case 5:
      return [{ key: "distance_mm", label: tr("距离", "Distance"), unit: "mm", decimals: 0 }];
    case 6:
      return [
        { key: "gpio1_mode", label: "GPIO1" },
        { key: "gpio2_mode", label: "GPIO2" },
      ];
    case 7:
      return [
        { key: "adc", label: "ADC", meterMax: 4095 },
        { key: "percent", label: tr("百分比", "Percent"), unit: "%", meterMax: 100, decimals: 1 },
        { key: "status", label: tr("状态", "Status"), kind: "switch" },
        { key: "direction", label: tr("方向", "Direction"), kind: "direction" },
      ];
    case 8:
      return [
        { key: "button", label: tr("按键", "Button"), kind: "button" },
        { key: "switch", label: tr("开关", "Switch"), kind: "switch" },
      ];
    case 9:
      return [{ key: "presence", label: tr("人体存在", "Presence"), kind: "presence" }];
    case 10:
      return [
        { key: "adc", label: "ADC", meterMax: 4095 },
        { key: "threshold", label: tr("阈值", "Threshold"), meterMax: 4095 },
      ];
    case 11:
      return [
        { key: "freq", label: tr("频率", "Frequency"), unit: "Hz", decimals: 0 },
        { key: "duty", label: tr("占空比", "Duty"), unit: "%", meterMax: 100, decimals: 0 },
        { key: "on", label: tr("输出", "Output"), kind: "buzzer" },
      ];
    case 15:
      return [
        { key: "temperature_c", label: tr("温度", "Temperature"), unit: "°C", decimals: 1 },
        { key: "humidity", label: tr("湿度", "Humidity"), unit: "%", decimals: 1 },
        { key: "pressure_hpa", label: tr("气压", "Pressure"), unit: "hPa", decimals: 1 },
        { key: "altitude_m", label: tr("海拔", "Altitude"), unit: "m", decimals: 1 },
      ];
    case 16:
      return [
        { key: "ax", label: "AX", unit: "mg", decimals: 0 },
        { key: "ay", label: "AY", unit: "mg", decimals: 0 },
        { key: "az", label: "AZ", unit: "mg", decimals: 0 },
        { key: "gx", label: "GX", unit: "dps", decimals: 1 },
        { key: "gy", label: "GY", unit: "dps", decimals: 1 },
        { key: "gz", label: "GZ", unit: "dps", decimals: 1 },
        { key: "temperature_c", label: tr("温度", "Temperature"), unit: "°C", decimals: 1 },
      ];
    case 17:
      return [{ key: "lux", label: tr("光照", "Light"), unit: "lx", decimals: 0 }];
    default:
      return [];
  }
}

function readingText(spec: ReadingSpec, raw: unknown): string {
  if (!hasValue(raw)) return "—";
  if (spec.kind === "direction") return directionText(raw);
  if (spec.kind === "buzzer") return onOffText(raw);
  if (spec.kind === "button" || spec.kind === "presence" || spec.kind === "switch") {
    if (spec.key === "status" || spec.key === "switch") {
      return Number(raw) ? tr("打开", "Open") : tr("关闭", "Closed");
    }
    if (spec.key === "presence") return Number(raw) ? tr("有人", "Present") : tr("无人", "Clear");
    return Number(raw) ? tr("按下", "Pressed") : tr("松开", "Released");
  }
  if (typeof raw === "string") return raw;
  return formatNumber(raw, spec.decimals ?? 0);
}

function primaryReading(device: ChainDevice): string {
  const type = Number(device.type || 0);
  switch (type) {
    case 1:
      return `${tr("计数", "Value")} ${formatNumber(device.value, 0)}`;
    case 2:
      return formatNumber(device.percent, 1) + "%";
    case 3:
      return readingText({ key: "button", label: "", kind: "button" }, device.button ?? device.status);
    case 4:
      return `X ${formatNumber(device.x, 0)} · Y ${formatNumber(device.y, 0)}`;
    case 5:
      return `${formatNumber(device.distance_mm, 0)} mm`;
    case 6:
      return `GPIO1 ${hasValue(device.gpio1_mode) ? String(device.gpio1_mode) : "—"} · GPIO2 ${hasValue(device.gpio2_mode) ? String(device.gpio2_mode) : "—"}`;
    case 7:
      return readingText({ key: "status", label: "", kind: "switch" }, device.status);
    case 8:
      return readingText({ key: "button", label: "", kind: "button" }, device.button);
    case 9:
      return readingText({ key: "presence", label: "", kind: "presence" }, device.presence);
    case 10:
      return `ADC ${formatNumber(device.adc, 0)}`;
    case 11:
      return Number(device.on) ? `${formatNumber(device.freq, 0)} Hz` : tr("关闭", "Off");
    case 14:
      return tr(`亮度 ${formatNumber(device.brightness, 0)}%`, `Brightness ${formatNumber(device.brightness, 0)}%`);
    case 15:
      return `${formatNumber(device.temperature_c, 1)}°C · ${formatNumber(device.humidity, 1)}%`;
    case 16:
      return `${tr("加速度", "Accel")} ${formatNumber(device.ax, 0)}, ${formatNumber(device.ay, 0)}, ${formatNumber(device.az, 0)} mg`;
    case 17:
      return `${formatNumber(device.lux, 0)} lx`;
    default:
      return tr("在线", "Online");
  }
}

function relativeTime(tsMs: unknown, nowMs?: number): string {
  const ts = numberValue(tsMs);
  if (ts === undefined) return "—";
  if (!nowMs) return `T+${formatNumber(ts / 1000, 1)}s`;
  const age = Math.max(0, nowMs - ts);
  if (age < 1000) return tr("刚刚", "just now");
  if (age < 60_000) return tr(`${Math.floor(age / 1000)} 秒前`, `${Math.floor(age / 1000)}s ago`);
  if (age < 3_600_000) return tr(`${Math.floor(age / 60_000)} 分钟前`, `${Math.floor(age / 60_000)}m ago`);
  if (age < 86_400_000) return tr(`${Math.floor(age / 3_600_000)} 小时前`, `${Math.floor(age / 3_600_000)}h ago`);
  return tr(`${Math.floor(age / 86_400_000)} 天前`, `${Math.floor(age / 86_400_000)}d ago`);
}

function eventRawHex(raw: unknown): string {
  if (typeof raw === "number" && Number.isFinite(raw)) {
    return `0x${Math.trunc(raw).toString(16).toUpperCase().padStart(2, "0")}`;
  }
  if (typeof raw === "string" && raw.trim()) {
    const text = raw.trim();
    return text.toLowerCase().startsWith("0x") ? text.toUpperCase() : text.toUpperCase();
  }
  return "0x00";
}

function envEventLabel(value: unknown): string {
  const bits = numberValue(value) ?? 0;
  const names = tr(
    ["温度", "湿度", "气压", "海拔"].join("|"),
    ["temperature", "humidity", "pressure", "altitude"].join("|"),
  ).split("|");
  const labels: string[] = [];
  for (let index = 0; index < 4; index += 1) {
    const state = (bits >> (index * 2)) & 0x03;
    if (state === 1) labels.push(tr(`${names[index]}过高`, `${names[index]} high`));
    else if (state === 2) labels.push(tr(`${names[index]}过低`, `${names[index]} low`));
  }
  return labels.length ? labels.join(tr("、", ", ")) : tr("环境状态变化", "Environment changed");
}

function imuEventLabel(value: unknown): string {
  const bits = numberValue(value) ?? 0;
  const labels: string[] = [];
  if (bits & 1) labels.push(tr("加速度异常", "Accel alert"));
  if (bits & 2) labels.push(tr("陀螺仪异常", "Gyro alert"));
  if (bits & 4) labels.push(tr("温度过高", "Temp high"));
  if (bits & 8) labels.push(tr("温度过低", "Temp low"));
  return labels.length ? labels.join(tr("、", ", ")) : tr("IMU 状态变化", "IMU changed");
}

function eventLabel(event: ChainEvent): string {
  const key = event.key || event.kind || "";
  switch (key) {
    case "single": return tr("单击", "Single click");
    case "double": return tr("双击", "Double click");
    case "long": return tr("长按", "Long press");
    case "open": return tr("打开", "Open");
    case "closed": return tr("关闭", "Closed");
    case "sound_high": return tr("声音超过阈值", "Sound above threshold");
    case "sound_low": return tr("声音低于阈值", "Sound below threshold");
    case "motion": return tr("检测到人", "Motion detected");
    case "motion_clear": return tr("人已离开", "Motion cleared");
    case "pedal_on": return tr("踏板开", "Pedal pressed");
    case "pedal_off": return tr("踏板关", "Pedal released");
    case "lux_low": return tr("光照低于阈值", "Light below threshold");
    case "lux_high": return tr("光照高于阈值", "Light above threshold");
    case "restored": return tr("恢复正常", "Restored");
    case "env": return envEventLabel(event.value);
    case "imu": return imuEventLabel(event.value);
    default:
      if (!event.key && event.detail) return event.detail;
      return tr(`事件 ${eventRawHex(event.raw)}`, `Event ${eventRawHex(event.raw)}`);
  }
}

export function ChainSummary(props: { devices: ChainDevice[] }) {
  if (!props.devices.length) {
    return (
      <div class="port-summary-box port-chain-summary">
        <div class="chain-mini-thumbs">
          <img class="device-thumb-xs" src="/devices/chain/unit_chain_bus.jpg" alt="M5 Chain" loading="lazy" />
        </div>
        <strong class="inline-reading-text">{tr("等待串联设备", "No Chain devices")}</strong>
      </div>
    );
  }
  return (
    <div class="port-summary-box port-chain-summary">
      <div class="chain-summary-top">
        <div class="chain-mini-thumbs">
          {props.devices.slice(0, 4).map((node, index) => (
            <img
              key={index}
              class="device-thumb-xs"
              src={chainImage(Number(node.type || 0), String(node.name || ""))}
              alt={String(node.name || "Chain")}
              title={`#${Number(node.index || index + 1)} ${String(node.name || "Chain")}`}
              loading="lazy"
            />
          ))}
        </div>
        <strong class="mono">{props.devices.length}</strong>
      </div>
      <div class="chain-summary-names">
        {props.devices.slice(0, 3).map((node, index) => (
          <span key={index}>{String(node.name || "Chain")}</span>
        ))}
        {props.devices.length > 3 && <span>+{props.devices.length - 3}</span>}
      </div>
    </div>
  );
}

export function ChainInspector(props: ChainInspectorProps) {
  const firstIndex = Number(props.devices[0]?.index || 1);
  const [selectedIndex, setSelectedIndex] = useState(firstIndex);
  const selected = props.devices.find((item) => Number(item.index) === selectedIndex) || props.devices[0];
  const selectedIdx = Number(selected?.index || selectedIndex || 1);
  const selectedType = Number(selected?.type || 0);
  const events = Array.isArray(selected?.events) ? (selected.events as ChainEvent[]) : [];
  const specs = readingSpecs(selectedType);

  const [color, setColor] = useState("#00aaff");
  const [brightness, setBrightness] = useState(50);
  const [buzzFreq, setBuzzFreq] = useState(1000);
  const [buzzDuty, setBuzzDuty] = useState(50);
  const [buzzOn, setBuzzOn] = useState(false);
  const [params, setParams] = useState<ChainParam[]>([]);
  const [paramsLoading, setParamsLoading] = useState(false);
  const [paramsError, setParamsError] = useState("");
  const [savingParam, setSavingParam] = useState("");
  const [paramErrors, setParamErrors] = useState<Record<string, string>>({});
  const paramsSeq = useRef(0);
  const selectedIdxRef = useRef(selectedIdx);

  useEffect(() => {
    setColor(typeof selected?.color === "string" ? selected.color : "#00aaff");
    setBrightness(numberValue(selected?.brightness) ?? 50);
    setBuzzFreq(numberValue(selected?.freq) ?? 1000);
    setBuzzDuty(numberValue(selected?.duty) ?? 50);
    setBuzzOn(Boolean(selected?.on));
  }, [selectedIdx, selected?.color, selected?.brightness, selected?.freq, selected?.duty, selected?.on]);

  useEffect(() => {
    selectedIdxRef.current = selectedIdx;
    setParams([]);
    setParamsError("");
    setParamErrors({});
    void loadParams(selectedIdx);
  }, [selectedIdx]);

  const run = (payload: Record<string, unknown>) => props.onAction(payload);

  async function loadParams(index: number) {
    const seq = ++paramsSeq.current;
    setParamsLoading(true);
    setParamsError("");
    try {
      const response = await run({ action: "params", index });
      if (seq !== paramsSeq.current || selectedIdxRef.current !== index) return;
      const next = chainParamsFromResponse(response);
      if (next) setParams(next);
      else setParamsError(chainResponseError(response) || tr("参数读取失败", "Failed to read parameters"));
    } catch (error) {
      if (seq === paramsSeq.current && selectedIdxRef.current === index) {
        setParamsError((error as Error).message || tr("参数读取失败", "Failed to read parameters"));
      }
    } finally {
      if (seq === paramsSeq.current && selectedIdxRef.current === index) setParamsLoading(false);
    }
  }

  async function saveParam(param: ChainParam, value: number) {
    const index = selectedIdx;
    setSavingParam(param.key);
    setParamErrors((previous) => ({ ...previous, [param.key]: "" }));
    try {
      const response = await run({ action: "param", index, key: param.key, value });
      if (selectedIdxRef.current !== index) return;
      const responseError = chainResponseError(response);
      if (responseError) {
        setParamErrors((previous) => ({ ...previous, [param.key]: responseError }));
        return;
      }
      const next = chainParamsFromResponse(response);
      if (next) setParams(next);
    } catch (error) {
      if (selectedIdxRef.current === index) {
        setParamErrors((previous) => ({ ...previous, [param.key]: (error as Error).message || tr("保存失败", "Save failed") }));
      }
    } finally {
      if (selectedIdxRef.current === index) setSavingParam("");
    }
  }

  const x = numberValue(selected?.x);
  const y = numberValue(selected?.y);
  const xMap = numberValue(selected?.x_map);
  const yMap = numberValue(selected?.y_map);

  return (
    <div class="chain-workspace">
      <div class="chain-bus-state">
        <span class={`chain-online-dot${props.ready === false ? " is-off" : ""}`} />
        <span>{props.ready === false ? tr("总线未就绪", "Bus not ready") : tr("总线已就绪", "Bus ready")}</span>
        <b>{tr(`${props.devices.length} 个节点`, `${props.devices.length} nodes`)}</b>
      </div>

      <div class="bench-chain-grid">
        {props.devices.map((item) => {
          const itemIndex = Number(item.index || 1);
          const itemType = Number(item.type || 0);
          const itemName = String(item.name || "Chain");
          const isTarget = selectedIdx === itemIndex;
          const dotColor = typeof item.color === "string" ? item.color : "#00aaff";
          return (
            <button
              key={itemIndex}
              type="button"
              class={`bench-chain-card${isTarget ? " is-active" : ""}`}
              onClick={() => setSelectedIndex(itemIndex)}
              title={`#${itemIndex} ${itemName}`}
            >
              <div class="bench-chain-card-visual">
                <img class="chain-card-thumb" src={chainImage(itemType, itemName)} alt={itemName} loading="lazy" />
                <div class="bench-chain-card-meta">
                  <div class="bench-chain-card-head">
                    <span class="bench-chain-idx">#{itemIndex}</span>
                    <b>{itemName}</b>
                    {!DISPLAY_TYPES.has(itemType) && <i class="chain-color-dot" style={{ background: dotColor }} />}
                  </div>
                  <div class="bench-chain-sub">
                    <span class={`chain-node-state${item.online === false ? " is-offline" : ""}`}>
                      {item.online === false ? tr("离线", "Offline") : tr("在线", "Online")}
                    </span>
                    <span class="mono">fw {String(item.firmware ?? "—")}</span>
                  </div>
                  <strong class="chain-card-primary" title={primaryReading(item)}>{primaryReading(item)}</strong>
                </div>
              </div>
            </button>
          );
        })}
      </div>

      {selected && (
        <div class="chain-detail">
          <div class="chain-detail-head">
            <div class="chain-detail-title">
              <img
                class="chain-detail-thumb"
                src={chainImage(selectedType, String(selected.name || "Chain"))}
                alt={String(selected.name || "Chain")}
              />
              <div>
                <div class="chain-detail-name-row">
                  <span class="bench-chain-idx">#{selectedIdx}</span>
                  <strong>{String(selected.name || "Chain")}</strong>
                </div>
                <small class="mono">0x{selectedType.toString(16).padStart(4, "0")} · fw {String(selected.firmware ?? "—")}</small>
              </div>
            </div>
            <span class={`chain-node-state${selected.online === false ? " is-offline" : ""}`}>
              {selected.online === false ? tr("离线", "Offline") : tr("在线", "Online")}
            </span>
          </div>

          <section class="chain-subblock">
            <div class="chain-subhead"><span>{tr("读数", "VALUES")}</span></div>
            {specs.length > 0 ? (
              <div class="chain-reading-grid">
                {specs.map((spec) => {
                  const raw = selectedType === 3 && spec.key === "button" && !hasValue(selected.button)
                    ? selected.status
                    : selected[spec.key];
                  const value = numberValue(raw);
                  const max = spec.meterMax;
                  return (
                    <div class={`chain-reading-tile${spec.meterMax ? " has-meter" : ""}`} key={spec.key}>
                      <span>{spec.label}</span>
                      <strong title={readingText(spec, raw)}>
                        {readingText(spec, raw)}
                        {spec.unit && hasValue(raw) && <small>{spec.unit}</small>}
                      </strong>
                      {max !== undefined && value !== undefined && (
                        <i class="chain-reading-meter"><em style={{ width: `${Math.max(0, Math.min(100, (value / max) * 100))}%` }} /></i>
                      )}
                    </div>
                  );
                })}
                {selectedType === 4 && x !== undefined && y !== undefined && (
                  <div class="chain-joystick-wrap">
                    <span class="chain-joystick">
                      <i style={{ left: `${Math.max(0, Math.min(100, (x / 65535) * 100))}%`, top: `${Math.max(0, Math.min(100, (y / 65535) * 100))}%` }} />
                    </span>
                    <small>{tr("摇杆位置", "Joystick position")}</small>
                    {(xMap !== undefined || yMap !== undefined) && (
                      <span class="chain-joystick-map">
                        <small>{tr("X 映射", "X map")} <b>{formatNumber(xMap, 0)}</b></small>
                        <small>{tr("Y 映射", "Y map")} <b>{formatNumber(yMap, 0)}</b></small>
                      </span>
                    )}
                  </div>
                )}
              </div>
            ) : (
              <div class="chain-empty-inline">{tr("该节点没有读数", "No readings for this node")}</div>
            )}
          </section>

          {!DISPLAY_TYPES.has(selectedType) && (
            <section class="chain-subblock">
              <div class="chain-subhead"><span>{tr("控制", "CONTROLS")}</span></div>
              <div class="chain-control-row">
                <input
                  class="hub-control color"
                  type="color"
                  value={color}
                  onInput={(event) => setColor(event.currentTarget.value)}
                  aria-label={tr("节点颜色", "Node color")}
                />
                <button class="hub-btn primary small" type="button" disabled={props.busy} onClick={() => void run({ action: "rgb", index: selectedIdx, led: 0, color })}>
                  {tr("设置颜色", "Set color")}
                </button>
                <label class="chain-inline-range">
                  <span>{tr("亮度", "Brightness")}</span>
                  <input type="range" min="0" max="100" value={brightness} onInput={(event) => setBrightness(Number(event.currentTarget.value))} />
                  <b class="mono">{brightness}%</b>
                </label>
                <button class="hub-btn small" type="button" disabled={props.busy} onClick={() => void run({ action: "brightness", index: selectedIdx, value: brightness })}>
                  {tr("应用亮度", "Apply")}
                </button>
              </div>

            {(selectedType === 1 || selectedType === 2 || selectedType === 7) && (
              <div class="chain-control-row">
                <span class="chain-control-label">{tr("方向", "Direction")}</span>
                <div class="chain-segment">
                  <button type="button" class={Number(selected.direction) === 0 ? "is-active" : ""} disabled={props.busy} onClick={() => void run({ action: "direction", index: selectedIdx, value: 0 })}>AB</button>
                  <button type="button" class={Number(selected.direction) === 1 ? "is-active" : ""} disabled={props.busy} onClick={() => void run({ action: "direction", index: selectedIdx, value: 1 })}>BA</button>
                </div>
                {selectedType === 1 && (
                  <button class="hub-btn small" type="button" disabled={props.busy} onClick={() => void run({ action: "reset", index: selectedIdx })}>
                    {tr("计数清零", "Reset count")}
                  </button>
                )}
              </div>
            )}

              {selectedType === 11 && (
                <div class="chain-control-row">
                  <span class="chain-control-label">{tr("蜂鸣器", "Buzzer")}</span>
                  <label class="chain-number-field">
                    <span>{tr("频率", "Freq")}</span>
                    <input class="hub-control" type="number" min="100" max="10000" value={buzzFreq} onInput={(event) => setBuzzFreq(Number(event.currentTarget.value))} />
                    <small>Hz</small>
                  </label>
                  <label class="chain-number-field">
                    <span>{tr("占空比", "Duty")}</span>
                    <input class="hub-control" type="number" min="0" max="100" value={buzzDuty} onInput={(event) => setBuzzDuty(Number(event.currentTarget.value))} />
                    <small>%</small>
                  </label>
                  <button class="hub-btn small primary" type="button" disabled={props.busy} onClick={() => { setBuzzOn(true); void run({ action: "buzzer", index: selectedIdx, on: true, freq: Math.min(10000, Math.max(100, buzzFreq || 1000)), duty: Math.min(100, Math.max(0, buzzDuty || 0)) }); }}>
                    {tr("开启", "On")}
                  </button>
                  <button class="hub-btn small" type="button" disabled={props.busy} onClick={() => { setBuzzOn(false); void run({ action: "buzzer", index: selectedIdx, on: false, freq: Math.min(10000, Math.max(100, buzzFreq || 1000)), duty: Math.min(100, Math.max(0, buzzDuty || 0)) }); }}>
                    {tr("关闭", "Off")}
                  </button>
                  <span class={`chain-buzzer-state${buzzOn ? " is-on" : ""}`}>{buzzOn ? tr("输出中", "Active") : tr("已关闭", "Idle")}</span>
                </div>
              )}
            </section>
          )}

          {DISPLAY_TYPES.has(selectedType) && (
            <ChainDisplayEditor
              key={selectedIdx}
              index={selectedIdx}
              type={selectedType}
              online={selected.online !== false}
              busy={props.busy}
              onAction={props.onAction}
            />
          )}

          <section class="chain-subblock">
            <div class="chain-subhead">
              <span>{tr("参数设置", "PARAMETERS")}</span>
              <button
                type="button"
                class="hub-btn tiny"
                disabled={props.busy || paramsLoading}
                onClick={() => void loadParams(selectedIdx)}
              >
                {paramsLoading ? "…" : tr("读取", "Read")}
              </button>
            </div>
            {paramsError && <div class="chain-param-error">{paramsError}</div>}
            {params.length > 0 ? (
              <div class="chain-param-grid">
                {params.map((param) => (
                  <ChainParamRow
                    key={param.key}
                    param={param}
                    busy={props.busy || paramsLoading || Boolean(savingParam)}
                    saving={savingParam === param.key}
                    error={paramErrors[param.key]}
                    onCommit={(value) => void saveParam(param, value)}
                  />
                ))}
              </div>
            ) : !paramsLoading && !paramsError ? (
              <div class="chain-empty-inline">{tr("暂无参数", "No parameters")}</div>
            ) : null}
          </section>

          {EVENT_TYPES.has(selectedType) && (
            <section class="chain-subblock">
              <div class="chain-subhead"><span>{tr("事件", "EVENTS")}</span><small>{tr("最近在前", "Newest first")}</small></div>
              {events.length > 0 ? (
                <ul class="chain-event-list">
                  {events.map((event, index) => (
                    <li key={`${String(event.ts_ms)}-${index}`}>
                      <time class="chain-event-time">{relativeTime(event.ts_ms, props.nowMs)}</time>
                      <span class="chain-event-text">{eventLabel(event)}</span>
                    </li>
                  ))}
                </ul>
              ) : (
                <div class="chain-empty-inline">{tr("暂无事件", "No events")}</div>
              )}
            </section>
          )}
        </div>
      )}
    </div>
  );
}
