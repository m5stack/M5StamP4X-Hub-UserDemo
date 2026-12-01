export interface Field {
  key: string;
  label: string;
  type: string;
  min?: number;
  max?: number;
  default?: number | boolean | string;
  options?: string;
  unit?: string;
}

export interface DeviceProfile {
  id: string;
  name: string;
  category: string;
  bus: string;
  mode: string;
  support: string;
  settings: Field[];
  metrics?: string;
  controls?: string;
  addresses?: number[];
  chip?: string;
  upstream?: string;
  note?: string;
}

export interface CustomInitCmd {
  write_hex?: string;
  tx_text?: string;
  append_crc?: string;
  wait_ms?: number;
}

export interface CustomPollSpec {
  write_hex?: string;
  tx_text?: string;
  append_crc?: string;
  wait_ms?: number;
  read_len?: number;
}

export interface CustomFieldSpec {
  key: string;
  label?: string;
  unit?: string;
  offset: number;
  type: "u8" | "i8" | "u16be" | "u16le" | "i16be" | "i16le" | "u24be" | "u32be" | "u32le" | "i32be" | "i32le" | "bit" | "hex" | "ascii";
  bit?: number;
  length?: number;
  mask?: number | string;
  shift?: number;
  scale?: number;
  add?: number;
  decimals?: number;
  as_number?: boolean;
}

export interface CustomActionSpec {
  name: string;
  label?: string;
  description?: string;
  address?: number | string;
  write_hex?: string;
  tx_text?: string;
  append_crc?: string;
  param_key?: string;
  param_type?: "number" | "hex" | "text" | "bool" | "none";
  param_default?: number | string | boolean;
  param_min?: number;
  param_max?: number;
  wait_ms?: number;
  read_len?: number;
}

export interface CustomProtocol {
  name?: string;
  bus?: "i2c" | "uart";
  address?: number | string;
  init_cmds?: CustomInitCmd[];
  poll?: CustomPollSpec;
  fields?: CustomFieldSpec[];
  actions?: CustomActionSpec[];
}

export interface PortState {
  id: number;
  mode: string;
  device: string;
  power: boolean;
  auto_read?: boolean;
  error: string;
  warnings: string[];
  metrics: Record<string, unknown>;
  pin_a: number;
  pin_b: number;
}

export interface PortConfig {
  id: number;
  power: boolean;
  mode: string;
  device: string;
  settings: Record<string, unknown>;
}

export interface HubConfig {
  schema: number;
  name: string;
  password_set: boolean;
  api_token_set?: boolean;
  open_port_api?: boolean;
  ap_enabled?: boolean;
  ap_ssid?: string;
  ap_password_set?: boolean;
  ap_channel: number;
  sta_enabled?: boolean;
  sta_ssid?: string;
  sta_password_set?: boolean;
  ports: PortConfig[];
}

export interface WifiScanItem {
  ssid: string;
  rssi: number;
  channel: number;
  secure: boolean;
}

export interface NetworkTransport {
  name: string;
  link?: boolean;
  ip: string;
  link_local?: boolean;
  enabled?: boolean;
  started?: boolean;
  connected?: boolean;
  ssid?: string;
  default_ssid?: string;
  secure?: boolean;
  channel?: number;
  error?: string;
}

export interface NetworkStatus {
  mac: string;
  hostname: string;
  mdns: string;
  primary_url: string;
  coprocessor: string;
  wifi_error?: string;
  transports: NetworkTransport[];
}

export interface SystemInfo {
  ok?: boolean;
  product: string;
  sku: string;
  firmware: string;
  built: string;
  idf: string;
  chip_revision: number;
  uptime_s: number;
  heap_free: number;
  psram_free: number;
  health: string;
  ioe_version: number;
  pmic_hw: number;
  pmic_fw: number;
  password_default: boolean;
  open_port_api?: boolean;
  led?: {
    auto: boolean;
    color: string;
    r: number;
    g: number;
    b: number;
  };
  usb_enabled?: boolean;
  usb_mounted?: boolean;
  network: NetworkStatus;
}

export interface UsbStorageStatus {
  enabled: boolean;
  mounted: boolean;
  vendor?: string;
  product?: string;
  capacity_mb?: number;
  free_mb?: number;
  logging?: boolean;
  log_file?: string;
  log_interval_s?: number;
  log_rows?: number;
  has_config?: boolean;
  has_ota?: boolean;
  error?: string;
  files?: Array<{ name: string; size: number }>;
}

export interface PowerStatus {
  ready: boolean;
  bus_mv?: number;
  shunt_uv?: number;
  current_ua?: number;
  power_uw?: number;
}

const TOKEN_KEY = "hub-token";

export function getToken(): string {
  try { return localStorage.getItem(TOKEN_KEY) || ""; } catch { return ""; }
}

export function setToken(token: string) {
  try { if (token) localStorage.setItem(TOKEN_KEY, token); else localStorage.removeItem(TOKEN_KEY); } catch { /* storage unavailable */ }
}

export interface ApiError extends Error {
  status?: number;
}

export async function request<T>(path: string, init: RequestInit = {}): Promise<T> {
  const headers = new Headers(init.headers);
  if (init.body && !headers.has("Content-Type")) headers.set("Content-Type", "application/json");
  const token = getToken();
  if (token) headers.set("Authorization", `Bearer ${token}`);
  const response = await fetch(path, { ...init, headers, cache: "no-store" });
  const data = await response.json().catch(() => ({}));
  if (!response.ok || data.ok === false) {
    const error = new Error(data.error || response.statusText || `HTTP ${response.status}`) as ApiError;
    error.status = response.status;
    throw error;
  }
  return data as T;
}

export function socketUrl(): string {
  const protocol = location.protocol === "https:" ? "wss:" : "ws:";
  return `${protocol}//${location.host}/ws`;
}
