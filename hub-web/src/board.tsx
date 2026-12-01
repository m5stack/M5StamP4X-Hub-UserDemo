import { useEffect, useRef, useState } from "preact/hooks";
import type { CustomProtocol, PortConfig, PortState } from "./api";
import type { BoardScene, PortVisual } from "./board3d";
import { tr } from "./i18n";

export interface SpecialPortNote {
  title: string;
  short: string;
  text: string;
}

/** Ports that share pins with on-board functions. Ids only; text comes from specialPortNote(). */
export const specialPortIds = [12, 13, 14, 15];

export function specialPortNote(id: number): SpecialPortNote | undefined {
  switch (id) {
    case 12: return {
      title: tr("UART0 / ROM 日志", "UART0 / ROM log"),
      short: "UART0",
      text: tr("G37/G38 是 UART0。上电时 ROM 会先从 G37 输出启动日志，Chain/UART 设备可能收到杂字节。",
        "G37/G38 are UART0. At power-on the ROM prints its boot log on G37, so Chain/UART devices may receive stray bytes."),
    };
    case 13: return {
      title: tr("系统 I2C", "System I2C"),
      short: tr("系统 I2C", "Sys I2C"),
      text: tr("G0/G1 与 PM1、IOE1、INA226 共用 I2C，只能配置为 I2C；0x40、0x4F、0x6E 为板载保留地址。",
        "G0/G1 share the I2C bus with PM1, IOE1 and INA226, so this port can only be I2C. 0x40, 0x4F and 0x6E are reserved on-board addresses."),
    };
    case 14: return {
      title: tr("USB1 复用", "Shared with USB1"),
      short: "USB1",
      text: tr("G26/G27 与 USB1 D-/D+ 共用，接 USB Host/Device 时不能同时作为普通 Grove IO。",
        "G26/G27 are shared with USB1 D-/D+. While USB host/device is in use they cannot be used as Grove IO."),
    };
    case 15: return {
      title: tr("FPC 屏复用", "Shared with FPC display"),
      short: "FPC",
      text: tr("G3/G2 与 FPC 屏复位、触摸中断共用，接屏幕时需避免占用这两个信号。",
        "G3/G2 are shared with the FPC display reset and touch interrupt. Leave them free when a display is attached."),
    };
    default: return undefined;
  }
}

export function modeLabel(mode: string): string {
  const labels: Record<string, string> = {
    off: tr("关闭", "Off"),
    gpio_in: tr("数字输入", "Digital in"),
    gpio_out: tr("数字输出", "Digital out"),
    pwm: "PWM",
    servo: tr("舵机", "Servo"),
    adc: "ADC",
    i2c: "I2C",
    uart: "UART",
    rgb: "RGB",
    chain: "Chain",
  };
  return labels[mode] || mode;
}

function compactNumber(value: number, digits = 1): string {
  if (!Number.isFinite(value)) return "—";
  return value.toFixed(digits).replace(/\.0+$/, "");
}

function firstMetric(metrics: Record<string, unknown>, keys: string[]): unknown {
  for (const key of keys) {
    if (metrics[key] !== undefined && metrics[key] !== null) return metrics[key];
  }
  return undefined;
}

export function portMetric(port?: PortState, config?: PortConfig): string {
  if (!port || port.mode === "off") return tr("未配置", "Off");
  const metrics = port.metrics || {};

  if (port.mode === "gpio_in" || port.mode === "gpio_out") {
    const la = Number(metrics.level_a ?? metrics.level ?? 0);
    const lb = Number(metrics.level_b ?? 0);
    return `A:${la ? tr("高", "H") : tr("低", "L")} · B:${lb ? tr("高", "H") : tr("低", "L")}`;
  }
  if (port.mode === "adc") {
    const v = metrics.voltage !== undefined ? `${compactNumber(Number(metrics.voltage), 2)}V` : `ADC ${metrics.raw ?? "—"}`;
    const lb = metrics.level_b !== undefined ? ` · B:${Number(metrics.level_b) ? tr("高", "H") : tr("低", "L")}` : "";
    return `${v}${lb}`;
  }
  if (port.mode === "servo") {
    return `${compactNumber(Number(metrics.angle ?? config?.settings?.angle ?? 90), 0)}°`;
  }
  if (port.mode === "pwm") {
    return `${compactNumber(Number(metrics.duty ?? config?.settings?.duty ?? 0), 0)}% · ${Number(metrics.freq ?? config?.settings?.freq ?? 1000)}Hz`;
  }

  // Custom protocol fields formatting
  const proto = config?.settings?.protocol as CustomProtocol | undefined;
  if (proto?.fields?.length) {
    const parts: string[] = [];
    for (const f of proto.fields) {
      if (metrics[f.key] !== undefined && metrics[f.key] !== null) {
        const val = typeof metrics[f.key] === "number" ? compactNumber(Number(metrics[f.key]), f.decimals ?? 2) : String(metrics[f.key]);
        parts.push(`${val}${f.unit ? ` ${f.unit}` : ""}`);
      }
    }
    if (parts.length > 0) return parts.slice(0, 3).join(" · ");
  }

  if (metrics.temperature_c !== undefined) {
    const humidity = metrics.humidity !== undefined ? ` · ${compactNumber(Number(metrics.humidity))}%` : "";
    return `${compactNumber(Number(metrics.temperature_c))}°C${humidity}`;
  }
  if (metrics.lux !== undefined) return `${compactNumber(Number(metrics.lux), 1)} lx`;
  if (metrics.co2_ppm !== undefined) return `${compactNumber(Number(metrics.co2_ppm), 0)} ppm`;
  if (metrics.eco2_ppm !== undefined) return `eCO2 ${compactNumber(Number(metrics.eco2_ppm), 0)} ppm`;
  const voltage = firstMetric(metrics, ["voltage", "bus_voltage", "voltage_v"]);
  if (voltage !== undefined) return `${compactNumber(Number(voltage), 2)} V`;
  const devices = metrics.devices;
  if (Array.isArray(devices)) {
    if (!devices.length) return tr("等待串联设备", "No Chain dev");
    const names = devices.slice(0, 2).map((d) => String((d as Record<string, unknown>).name || "Chain").replace(/^Chain\s+/i, ""));
    const suffix = devices.length > 2 ? "…" : "";
    return tr(`${devices.length} 台 · ${names.join("/")}${suffix}`, `${devices.length} · ${names.join("/")}${suffix}`);
  }
  if (metrics.count !== undefined && metrics.effect !== undefined) {
    return tr(`${Number(metrics.count)} 灯 · ${String(metrics.effect)}`, `${Number(metrics.count)} LEDs · ${String(metrics.effect)}`);
  }
  const addresses = metrics.addresses;
  if (Array.isArray(addresses)) return addresses.length ? tr(`${addresses.length} 个地址`, `${addresses.length} addr`) : tr("总线空闲", "Bus idle");
  if (metrics.rx !== undefined && String(metrics.rx).length > 0) return `RX ${String(metrics.rx).slice(-12)}`;
  return modeLabel(port.mode);
}

function portState(port?: PortState): PortVisual["state"] {
  if (port?.error) return "error";
  if (port && (port.power || port.mode !== "off")) return "online";
  return "idle";
}

function webglAvailable(): boolean {
  try {
    const canvas = document.createElement("canvas");
    return Boolean(canvas.getContext("webgl2") || canvas.getContext("webgl"));
  } catch {
    return false;
  }
}

export function PortBoard(props: {
  ports: PortState[];
  config: PortConfig[];
  selected: number;
  onSelect: (id: number) => void;
  onSelectLed?: () => void;
  onSelectUsb?: () => void;
  ledColor?: string;
  usbEnabled?: boolean;
  usbMounted?: boolean;
  ethernetUp?: boolean;
}) {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const labelRef = useRef<HTMLDivElement>(null);
  const sceneRef = useRef<BoardScene | null>(null);
  const focusRef = useRef<number>(props.selected);
  const selectRef = useRef(props.onSelect);
  const selectLedRef = useRef(props.onSelectLed);
  const selectUsbRef = useRef(props.onSelectUsb);
  selectRef.current = props.onSelect;
  selectLedRef.current = props.onSelectLed;
  selectUsbRef.current = props.onSelectUsb;
  const [status, setStatus] = useState<"loading" | "ready" | "error">("loading");
  const [error, setError] = useState("");
  const [hovered, setHovered] = useState<number | null>(null);
  const focus = hovered ?? props.selected;
  focusRef.current = focus;

  const lookup = (id: number) => ({
    port: props.ports.find((item) => item.id === id),
    config: props.config.find((item) => item.id === id),
  });

  // Create the scene once; three.js is loaded lazily so the rest of the UI is not blocked.
  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    if (!webglAvailable()) {
      setError(tr("浏览器未启用 WebGL，无法显示 3D 模型。", "WebGL is not available in this browser, so the 3D model cannot be shown."));
      setStatus("error");
      return;
    }
    let cancelled = false;
    import("./board3d").then(({ BoardScene }) => {
      if (cancelled) return;
      const scene = new BoardScene(canvas, {
        onSelect: (id) => selectRef.current(id),
        onSelectLed: () => selectLedRef.current?.(),
        onSelectUsb: () => selectUsbRef.current?.(),
        onHover: setHovered,
        onReady: () => setStatus("ready"),
        onError: (message) => { setError(message); setStatus("error"); },
      });
      scene.onFrame = () => placeLabel(scene);
      sceneRef.current = scene;
    }).catch(() => { setError(tr("3D 模块加载失败。", "Failed to load the 3D module.")); setStatus("error"); });
    return () => {
      cancelled = true;
      sceneRef.current?.dispose();
      sceneRef.current = null;
    };
  }, []);

  function placeLabel(scene: BoardScene) {
    const label = labelRef.current;
    if (!label) return;
    const point = scene.screenPosition(focusRef.current);
    label.style.visibility = point ? "visible" : "hidden";
    if (point) label.style.transform = `translate(${Math.round(point.x)}px, ${Math.round(point.y)}px)`;
  }

  useEffect(() => {
    sceneRef.current?.setPorts(Array.from({ length: 16 }, (_, id) => {
      const { port } = lookup(id);
      if (id === 14 && props.usbEnabled) {
        return { id, state: "online" as const };
      }
      const rgbColor = port?.mode === "rgb" && typeof port.metrics?.color === "string" ? port.metrics.color : undefined;
      return { id, state: portState(port), color: rgbColor };
    }));
  }, [props.ports, props.config, props.usbEnabled, status]);

  useEffect(() => { sceneRef.current?.setSelected(props.selected); }, [props.selected, status]);
  useEffect(() => { sceneRef.current?.setEthernetLink(Boolean(props.ethernetUp)); }, [props.ethernetUp, status]);
  useEffect(() => { if (props.ledColor) sceneRef.current?.setStatusLed(props.ledColor); }, [props.ledColor, status]);
  useEffect(() => { sceneRef.current?.setUsbActive(Boolean(props.usbEnabled), Boolean(props.usbMounted)); }, [props.usbEnabled, props.usbMounted, status]);
  useEffect(() => { if (sceneRef.current) placeLabel(sceneRef.current); }, [focus, status]);

  const focusInfo = lookup(focus);
  const focusUsb = focus === 14 && Boolean(props.usbEnabled);
  const focusMode = focusUsb ? tr("USB-A 存储", "USB-A Storage") : modeLabel(focusInfo.port?.mode || "off");
  const focusState = focusUsb ? "online" : portState(focusInfo.port);
  const focusReading = focusUsb
    ? (props.usbMounted ? tr("U 盘已挂载", "Drive mounted") : tr("USB-A 已开启", "USB-A active"))
    : portMetric(focusInfo.port, focusInfo.config);
  const ids = Array.from({ length: 16 }, (_, id) => id);

  return (
    <div class={`board3d board3d-${status}`}>
      <canvas ref={canvasRef} class="board3d-canvas" aria-hidden="true" />
      {status === "ready" && (
        <div ref={labelRef} class={`board3d-label state-${focusState}${hovered !== null && hovered !== props.selected ? " is-hover" : ""}`} aria-hidden="true">
          <div class="board3d-label-card">
            <b>PORT.{String(focus).padStart(2, "0")}</b>
            {(focusUsb || (focusInfo.port?.mode && focusInfo.port.mode !== "off")) && <span>{focusMode}</span>}
            <em>{focusReading}</em>
            {specialPortNote(focus) && <i>{specialPortNote(focus)!.short}</i>}
          </div>
        </div>
      )}
      {status === "loading" && <div class="board3d-status">{tr("正在加载 3D 模型…", "Loading 3D model…")}</div>}
      {status === "error" && <div class="board3d-status is-error">{error || tr("3D 模型不可用", "3D model unavailable")}{tr("，可用端口卡片选择。", " Use the port cards to select a port.")}</div>}
      <div class="board3d-toolbar">
        {props.onSelectUsb && (
          <button type="button" class="board3d-led-pill" title={tr("点击配置 USB-A U 盘存储", "Configure USB-A storage")} onClick={props.onSelectUsb}>
            <i style={{ background: props.usbMounted ? "#168a63" : props.usbEnabled ? "#087ac1" : "#94a3b8" }} />
            <span>USB-A</span>
          </button>
        )}
        {props.onSelectLed && (
          <button type="button" class="board3d-led-pill" title={tr("点击配置板载 RGB 指示灯", "Configure on-board RGB LED")} onClick={props.onSelectLed}>
            <i style={{ background: props.ledColor || "#00ff00" }} />
            <span>RGB</span>
          </button>
        )}
        <button type="button" class="board3d-reset" aria-label={tr("放大视角", "Zoom in")} title={tr("放大", "Zoom in")} onClick={() => sceneRef.current?.zoom(0.84)} disabled={status !== "ready"}>
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 5v14M5 12h14" /></svg>
        </button>
        <button type="button" class="board3d-reset" aria-label={tr("缩小视角", "Zoom out")} title={tr("缩小", "Zoom out")} onClick={() => sceneRef.current?.zoom(1.18)} disabled={status !== "ready"}>
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M5 12h14" /></svg>
        </button>
        <button type="button" class="board3d-reset" aria-label={tr("复位视角", "Reset view")} title={tr("复位视角", "Reset view")} onClick={() => sceneRef.current?.resetView()} disabled={status !== "ready"}>
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 12a9 9 0 1 0 3-6.7L3 8" /><path d="M3 3v5h5" /></svg>
        </button>
      </div>
      {status === "ready" && (
        <div class="board3d-hint" aria-hidden="true">{tr("拖动旋转 · 双击复位 · 点击插座或 RGB 孔配置", "Drag to orbit · Double-click to reset · Click socket or RGB")}</div>
      )}
      <div class="sr-only" role="group" aria-label={tr("Grove 端口", "Grove ports")}>
        {ids.map((id) => {
          const { port, config } = lookup(id);
          return (
            <button key={id} type="button" aria-pressed={props.selected === id} onClick={() => props.onSelect(id)}>
              PORT.{id} {modeLabel(port?.mode || "off")} {portMetric(port, config)} G{port?.pin_a ?? "-"}/G{port?.pin_b ?? "-"}
            </button>
          );
        })}
      </div>
    </div>
  );
}

