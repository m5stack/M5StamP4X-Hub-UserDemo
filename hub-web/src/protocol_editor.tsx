import { useEffect, useState } from "preact/hooks";
import {
  request,
  type CustomActionSpec,
  type CustomFieldSpec,
  type CustomInitCmd,
  type CustomProtocol,
  type PortConfig,
  type PortState,
} from "./api";
import { tr } from "./i18n";
import {
  BUILTIN_I2C_TEMPLATES,
  buildCurlCommand,
  buildHttpProtocolDocs,
  cloneProtocolForDevice,
  type HttpEndpointDoc,
} from "./protocols";

async function writeClipboard(text: string): Promise<boolean> {
  try {
    if (navigator.clipboard?.writeText) {
      await navigator.clipboard.writeText(text);
      return true;
    }
  } catch {
    // fallback below
  }
  const ta = document.createElement("textarea");
  ta.value = text;
  ta.setAttribute("readonly", "");
  ta.style.position = "fixed";
  ta.style.opacity = "0";
  document.body.appendChild(ta);
  ta.select();
  let ok = false;
  try {
    ok = document.execCommand("copy");
  } catch {
    ok = false;
  }
  ta.remove();
  return ok;
}

const FIELD_TYPES: CustomFieldSpec["type"][] = [
  "u8", "i8", "u16be", "u16le", "i16be", "i16le", "u24be", "u32be", "u32le", "i32be", "i32le", "bit", "hex", "ascii",
];

export function ProtocolWorkbench(props: {
  portId: number;
  config: PortConfig;
  runtime?: PortState;
  scannedAddresses: number[];
  onSavePort: (id: number, patch: Partial<PortConfig>) => Promise<void>;
}) {
  const mode = props.config.mode;
  const device = props.config.device;
  const isCustom = device === "i2c.custom" || device === "uart.custom" || Boolean(props.config.settings?.protocol);
  const canCloneBuiltin = mode === "i2c" && !isCustom && Boolean(BUILTIN_I2C_TEMPLATES[device]);

  const [tab, setTab] = useState<"visual" | "json">("visual");
  const [proto, setProto] = useState<CustomProtocol>(() => {
    if (props.config.settings?.protocol && typeof props.config.settings.protocol === "object") {
      return JSON.parse(JSON.stringify(props.config.settings.protocol)) as CustomProtocol;
    }
    return cloneProtocolForDevice(device, props.scannedAddresses[0]);
  });
  const [jsonText, setJsonText] = useState("");
  const [jsonErr, setJsonErr] = useState("");
  const [saving, setSaving] = useState(false);
  const [saveNote, setSaveNote] = useState<{ tone: "ok" | "error"; text: string } | null>(null);

  useEffect(() => {
    if (props.config.settings?.protocol && typeof props.config.settings.protocol === "object") {
      const next = JSON.parse(JSON.stringify(props.config.settings.protocol)) as CustomProtocol;
      setProto(next);
      setJsonText(JSON.stringify(next, null, 2));
      setJsonErr("");
    }
  }, [props.portId, device, JSON.stringify(props.config.settings?.protocol || null)]);

  async function commitProtocol(nextProto: CustomProtocol) {
    setSaving(true);
    setSaveNote(null);
    try {
      const targetDevice = mode === "uart" ? "uart.custom" : "i2c.custom";
      const nextSettings = {
        ...props.config.settings,
        auto_read: props.config.settings?.auto_read ?? true,
        protocol: nextProto,
      };
      await props.onSavePort(props.portId, {
        power: props.config.power || true,
        mode: mode === "uart" ? "uart" : "i2c",
        device: targetDevice,
        settings: nextSettings,
      });
      setProto(nextProto);
      setJsonText(JSON.stringify(nextProto, null, 2));
      setSaveNote({ tone: "ok", text: tr("协议配置已同步写入设备并立即运行", "Protocol synced to device and running") });
    } catch (err) {
      setSaveNote({ tone: "error", text: (err as Error).message });
    } finally {
      setSaving(false);
    }
  }

  async function enableCustomEditor() {
    const cloned = cloneProtocolForDevice(device, props.scannedAddresses[0]);
    await commitProtocol(cloned);
  }

  function updateField(index: number, patch: Partial<CustomFieldSpec>) {
    const nextFields = [...(proto.fields || [])];
    nextFields[index] = { ...nextFields[index], ...patch };
    setProto({ ...proto, fields: nextFields });
  }

  function updateAction(index: number, patch: Partial<CustomActionSpec>) {
    const nextActions = [...(proto.actions || [])];
    nextActions[index] = { ...nextActions[index], ...patch };
    setProto({ ...proto, actions: nextActions });
  }

  function updateInit(index: number, patch: Partial<CustomInitCmd>) {
    const nextInits = [...(proto.init_cmds || [])];
    nextInits[index] = { ...nextInits[index], ...patch };
    setProto({ ...proto, init_cmds: nextInits });
  }

  return (
    <section class="proto-workbench">
      {saveNote && <div class={`bench-test-result ${saveNote.tone}`}>{saveNote.text}</div>}

      {(mode === "i2c" || mode === "uart") && !isCustom && (
        <div class="proto-clone-banner">
          <span>
            {canCloneBuiltin
              ? tr("当前使用内置驱动，可一键克隆为可编辑协议以手动调整寄存器、换算公式或新增 HTTP 动作。", "Using built-in driver. Clone it to customize registers, formulas, or HTTP actions.")
              : tr("可开启自定义协议工作台，手动编写或修改寄存器/串口帧解析与 HTTP 控制指令。", "Enable custom protocol editor to define registers/frames, metrics, and HTTP actions.")}
          </span>
          <button type="button" class="hub-btn small primary" disabled={saving} onClick={() => void enableCustomEditor()}>
            {canCloneBuiltin ? tr("克隆为可编辑协议", "Clone to Editable Protocol") : tr("开启自定义协议编辑", "New Custom Protocol")}
          </button>
        </div>
      )}

      {isCustom && (
        <div class="proto-editor-card">
          <div class="proto-editor-head">
            <div class="proto-editor-title">
              <strong>{tr("可编程外设协议编辑器", "Programmable Protocol Editor")}</strong>
              <small>{tr("仅保存在设备端口配置中，离线重启照常生效", "Stored in device NVS; runs autonomously offline")}</small>
            </div>
            <div class="proto-editor-tabs">
              <button
                type="button"
                class={tab === "visual" ? "active" : ""}
                onClick={() => {
                  if (tab === "json") {
                    try {
                      const parsed = JSON.parse(jsonText) as CustomProtocol;
                      setProto(parsed);
                      setJsonErr("");
                    } catch (e) {
                      setJsonErr((e as Error).message);
                      return;
                    }
                  }
                  setTab("visual");
                }}
              >
                {tr("可视化表格", "Visual Table")}
              </button>
              <button
                type="button"
                class={tab === "json" ? "active" : ""}
                onClick={() => {
                  setJsonText(JSON.stringify(proto, null, 2));
                  setJsonErr("");
                  setTab("json");
                }}
              >
                {tr("JSON 源码", "JSON Source")}
              </button>
            </div>
          </div>

          {tab === "visual" ? (
            <div class="proto-visual-body">
              <div class="proto-basic-grid">
                <label class="hub-field">
                  <span>{tr("外设名称", "Device Name")}</span>
                  <input
                    class="hub-control small-input"
                    value={proto.name || ""}
                    onInput={(e) => setProto({ ...proto, name: e.currentTarget.value })}
                  />
                </label>
                {mode === "i2c" && (
                  <label class="hub-field">
                    <span>{tr("I2C 从机地址 (HEX/十进制)", "I2C Address")}</span>
                    <input
                      class="hub-control small-input mono"
                      value={String(proto.address ?? "0x44")}
                      onInput={(e) => setProto({ ...proto, address: e.currentTarget.value })}
                    />
                  </label>
                )}
                <label class="hub-field">
                  <span>{mode === "i2c" ? tr("轮询写寄存器 HEX", "Poll Write HEX") : tr("轮询查询帧 HEX", "Poll TX HEX")}</span>
                  <input
                    class="hub-control small-input mono"
                    placeholder={mode === "i2c" ? "24 00" : "01 03 00 00 00 02"}
                    value={proto.poll?.write_hex || ""}
                    onInput={(e) => setProto({ ...proto, poll: { ...proto.poll, write_hex: e.currentTarget.value } })}
                  />
                </label>
                {mode === "uart" && (
                  <label class="hub-field">
                    <span>{tr("或轮询文本指令", "Or Poll ASCII Text")}</span>
                    <input
                      class="hub-control small-input mono"
                      placeholder="READ\r\n"
                      value={proto.poll?.tx_text || ""}
                      onInput={(e) => setProto({ ...proto, poll: { ...proto.poll, tx_text: e.currentTarget.value } })}
                    />
                  </label>
                )}
                <label class="hub-field">
                  <span>{tr("写后等待 (ms)", "Wait (ms)")}</span>
                  <input
                    class="hub-control small-input"
                    type="number"
                    min="0"
                    max="250"
                    value={Number(proto.poll?.wait_ms ?? 10)}
                    onInput={(e) => setProto({ ...proto, poll: { ...proto.poll, wait_ms: Number(e.currentTarget.value) } })}
                  />
                </label>
                <label class="hub-field">
                  <span>{tr("读取字节数", "Read Bytes")}</span>
                  <input
                    class="hub-control small-input"
                    type="number"
                    min="0"
                    max="64"
                    value={Number(proto.poll?.read_len ?? 2)}
                    onInput={(e) => setProto({ ...proto, poll: { ...proto.poll, read_len: Number(e.currentTarget.value) } })}
                  />
                </label>
                <label class="hub-field">
                  <span>{tr("发送校验附加", "Append Checksum")}</span>
                  <select
                    class="hub-control small-input"
                    value={proto.poll?.append_crc || "none"}
                    onChange={(e) => setProto({ ...proto, poll: { ...proto.poll, append_crc: e.currentTarget.value } })}
                  >
                    <option value="none">{tr("无", "None")}</option>
                    <option value="modbus16">Modbus CRC16</option>
                    <option value="sum8">SUM8</option>
                    <option value="xor8">XOR8</option>
                  </select>
                </label>
              </div>

              {/* Init commands */}
              <div class="proto-subtable-wrap">
                <div class="proto-subtable-head">
                  <span>{tr("初始化指令序列 (上电执行一次)", "Init Commands")}</span>
                  <button
                    type="button"
                    class="chain-clear-btn"
                    onClick={() => setProto({ ...proto, init_cmds: [...(proto.init_cmds || []), { write_hex: "", wait_ms: 10 }] })}
                  >
                    + {tr("添加初始化帧", "Add Init Cmd")}
                  </button>
                </div>
                {(proto.init_cmds?.length || 0) > 0 && (
                  <table class="proto-edit-table">
                    <thead>
                      <tr>
                        <th>{tr("发送 HEX", "Write HEX")}</th>
                        {mode === "uart" && <th>{tr("或发送文本", "Or ASCII")}</th>}
                        <th>{tr("延时 ms", "Wait ms")}</th>
                        <th />
                      </tr>
                    </thead>
                    <tbody>
                      {proto.init_cmds!.map((cmd, idx) => (
                        <tr key={idx}>
                          <td><input class="hub-control table-input mono" value={cmd.write_hex || ""} onInput={(e) => updateInit(idx, { write_hex: e.currentTarget.value })} /></td>
                          {mode === "uart" && <td><input class="hub-control table-input mono" value={cmd.tx_text || ""} onInput={(e) => updateInit(idx, { tx_text: e.currentTarget.value })} /></td>}
                          <td><input class="hub-control table-input" type="number" min="0" max="250" value={cmd.wait_ms ?? 10} onInput={(e) => updateInit(idx, { wait_ms: Number(e.currentTarget.value) })} /></td>
                          <td>
                            <button type="button" class="proto-row-del" onClick={() => setProto({ ...proto, init_cmds: proto.init_cmds!.filter((_, i) => i !== idx) })}>×</button>
                          </td>
                        </tr>
                      ))}
                    </tbody>
                  </table>
                )}
              </div>

              {/* Parsed telemetry fields */}
              <div class="proto-subtable-wrap">
                <div class="proto-subtable-head">
                  <span>{tr("响应字节解析字段 (自动输出到 HTTP metrics)", "Response Telemetry Fields")}</span>
                  <button
                    type="button"
                    class="chain-clear-btn"
                    onClick={() =>
                      setProto({
                        ...proto,
                        fields: [
                          ...(proto.fields || []),
                          { key: `field_${(proto.fields?.length || 0) + 1}`, label: "", unit: "", offset: 0, type: "u16be", scale: 1, add: 0, decimals: 2 },
                        ],
                      })
                    }
                  >
                    + {tr("添加解析字段", "Add Field")}
                  </button>
                </div>
                <div class="proto-table-scroll">
                  <table class="proto-edit-table">
                    <thead>
                      <tr>
                        <th>{tr("字段 Key", "Key")}</th>
                        <th>{tr("名称", "Label")}</th>
                        <th>{tr("单位", "Unit")}</th>
                        <th>{tr("字节偏移", "Offset")}</th>
                        <th>{tr("数据类型", "Type")}</th>
                        <th>{tr("乘系数 Scale", "Scale")}</th>
                        <th>{tr("加偏移 Add", "Add")}</th>
                        <th />
                      </tr>
                    </thead>
                    <tbody>
                      {(proto.fields || []).map((f, idx) => (
                        <tr key={idx}>
                          <td><input class="hub-control table-input mono" value={f.key} onInput={(e) => updateField(idx, { key: e.currentTarget.value })} /></td>
                          <td><input class="hub-control table-input" value={f.label || ""} onInput={(e) => updateField(idx, { label: e.currentTarget.value })} /></td>
                          <td><input class="hub-control table-input" value={f.unit || ""} onInput={(e) => updateField(idx, { unit: e.currentTarget.value })} /></td>
                          <td><input class="hub-control table-input" type="number" min="0" max="63" value={f.offset} onInput={(e) => updateField(idx, { offset: Number(e.currentTarget.value) })} /></td>
                          <td>
                            <select class="hub-control table-input mono" value={f.type} onChange={(e) => updateField(idx, { type: e.currentTarget.value as CustomFieldSpec["type"] })}>
                              {FIELD_TYPES.map((t) => <option key={t} value={t}>{t}</option>)}
                            </select>
                          </td>
                          <td><input class="hub-control table-input mono" type="number" step="any" value={f.scale ?? 1} onInput={(e) => updateField(idx, { scale: Number(e.currentTarget.value) })} /></td>
                          <td><input class="hub-control table-input mono" type="number" step="any" value={f.add ?? 0} onInput={(e) => updateField(idx, { add: Number(e.currentTarget.value) })} /></td>
                          <td>
                            <button type="button" class="proto-row-del" onClick={() => setProto({ ...proto, fields: (proto.fields || []).filter((_, i) => i !== idx) })}>×</button>
                          </td>
                        </tr>
                      ))}
                    </tbody>
                  </table>
                </div>
              </div>

              {/* Custom HTTP Actions */}
              <div class="proto-subtable-wrap">
                <div class="proto-subtable-head">
                  <span>{tr("自定义 HTTP 控制动作 (生成专属 POST action 接口)", "Custom HTTP Control Actions")}</span>
                  <button
                    type="button"
                    class="chain-clear-btn"
                    onClick={() =>
                      setProto({
                        ...proto,
                        actions: [
                          ...(proto.actions || []),
                          { name: `cmd_${(proto.actions?.length || 0) + 1}`, label: "", write_hex: "00 {value:u8}", param_key: "value", param_type: "number", param_default: 1 },
                        ],
                      })
                    }
                  >
                    + {tr("添加控制动作", "Add Action")}
                  </button>
                </div>
                {(proto.actions?.length || 0) > 0 && (
                  <div class="proto-table-scroll">
                    <table class="proto-edit-table">
                      <thead>
                        <tr>
                          <th>{tr("动作名 action", "Action Name")}</th>
                          <th>{tr("说明", "Label")}</th>
                          <th>{mode === "uart" ? tr("发送 HEX 或 {text} 模板", "HEX Template") : tr("发送 HEX 模板 (如 11 {value:u8})", "Write HEX Template")}</th>
                          {mode === "uart" && <th>{tr("文本模板", "ASCII Template")}</th>}
                          <th>{tr("参数名", "Param Key")}</th>
                          <th>{tr("参数类型", "Param Type")}</th>
                          <th>{tr("回读字节", "Read Len")}</th>
                          <th />
                        </tr>
                      </thead>
                      <tbody>
                        {proto.actions!.map((act, idx) => (
                          <tr key={idx}>
                            <td><input class="hub-control table-input mono" value={act.name} onInput={(e) => updateAction(idx, { name: e.currentTarget.value })} /></td>
                            <td><input class="hub-control table-input" value={act.label || ""} onInput={(e) => updateAction(idx, { label: e.currentTarget.value })} /></td>
                            <td><input class="hub-control table-input mono" placeholder="11 {value:u8}" value={act.write_hex || ""} onInput={(e) => updateAction(idx, { write_hex: e.currentTarget.value })} /></td>
                            {mode === "uart" && <td><input class="hub-control table-input mono" placeholder="AT+{text}\r\n" value={act.tx_text || ""} onInput={(e) => updateAction(idx, { tx_text: e.currentTarget.value })} /></td>}
                            <td><input class="hub-control table-input mono" value={act.param_key || "value"} onInput={(e) => updateAction(idx, { param_key: e.currentTarget.value })} /></td>
                            <td>
                              <select class="hub-control table-input" value={act.param_type || "number"} onChange={(e) => updateAction(idx, { param_type: e.currentTarget.value as CustomActionSpec["param_type"] })}>
                                <option value="number">number</option>
                                <option value="hex">hex</option>
                                <option value="text">text</option>
                                <option value="bool">bool</option>
                                <option value="none">none</option>
                              </select>
                            </td>
                            <td><input class="hub-control table-input" type="number" min="0" max="64" value={act.read_len ?? 0} onInput={(e) => updateAction(idx, { read_len: Number(e.currentTarget.value) })} /></td>
                            <td>
                              <button type="button" class="proto-row-del" onClick={() => setProto({ ...proto, actions: proto.actions!.filter((_, i) => i !== idx) })}>×</button>
                            </td>
                          </tr>
                        ))}
                      </tbody>
                    </table>
                  </div>
                )}
              </div>

              <div class="proto-save-bar">
                {props.runtime?.metrics?.raw_hex !== undefined && (
                  <small class="mono">{tr("最近原始回包", "Last raw RX")}: {String(props.runtime.metrics.raw_hex)}</small>
                )}
                <button type="button" class="hub-btn primary small" disabled={saving} onClick={() => void commitProtocol(proto)}>
                  {saving ? tr("写入中…", "Syncing…") : tr("更新协议到设备", "Sync Protocol to Device")}
                </button>
              </div>
            </div>
          ) : (
            <div class="proto-json-body">
              <textarea
                class="hub-control proto-json-textarea mono"
                rows={12}
                value={jsonText}
                onInput={(e) => {
                  setJsonText(e.currentTarget.value);
                  setJsonErr("");
                }}
              />
              {jsonErr && <div class="bench-test-result error">{jsonErr}</div>}
              <div class="proto-save-bar">
                <small>{tr("可直接粘贴或修改协议 JSON，点击右侧更新写入设备", "Edit protocol JSON directly and sync to device")}</small>
                <button
                  type="button"
                  class="hub-btn primary small"
                  disabled={saving}
                  onClick={() => {
                    try {
                      const parsed = JSON.parse(jsonText) as CustomProtocol;
                      setJsonErr("");
                      void commitProtocol(parsed);
                    } catch (e) {
                      setJsonErr((e as Error).message);
                    }
                  }}
                >
                  {saving ? tr("写入中…", "Syncing…") : tr("解析并写入设备", "Parse & Sync to Device")}
                </button>
              </div>
            </div>
          )}
        </div>
      )}
    </section>
  );
}

export function HttpProtocolTable(props: {
  portId: number;
  config?: PortConfig;
  runtime?: PortState;
  baseUrl: string;
  apiToken: string;
  openPortApi: boolean;
  onRefresh: () => Promise<void>;
}) {
  const [copiedKey, setCopiedKey] = useState("");
  const [testResult, setTestResult] = useState<{ id: string; ok: boolean; text: string } | null>(null);
  const [runningId, setRunningId] = useState("");

  const docs = buildHttpProtocolDocs(props.portId, props.config, props.runtime);
  const effectiveBase = props.baseUrl && props.baseUrl !== "http://0.0.0.0" ? props.baseUrl : location.origin;

  async function copy(id: string, text: string) {
    if (await writeClipboard(text)) {
      setCopiedKey(id);
      window.setTimeout(() => setCopiedKey((prev) => (prev === id ? "" : prev)), 1400);
    }
  }

  async function tryEndpoint(doc: HttpEndpointDoc) {
    setRunningId(doc.id);
    try {
      const res = await request<Record<string, unknown>>(doc.path, {
        method: doc.method,
        body: doc.body ? JSON.stringify(doc.body) : undefined,
      });
      setTestResult({ id: doc.id, ok: true, text: JSON.stringify(res, null, 2) });
      await props.onRefresh();
    } catch (err) {
      setTestResult({ id: doc.id, ok: false, text: (err as Error).message });
    } finally {
      setRunningId("");
    }
  }

  return (
    <section class="http-proto-section">
      <div class="http-proto-head">
        <div>
          <h4>{tr("HTTP 网络控制协议表", "HTTP Network Control Protocol")}</h4>
          <small>
            {tr("基地址", "Base")}: <code class="mono">{effectiveBase}</code> ·{" "}
            {props.openPortApi
              ? tr("当前已开启「局域网端口控制免鉴权」，外部可直接调用", "LAN open port API enabled (no token required)")
              : tr("请求头需携带持久 Authorization: Bearer <API_Token>（可在系统设置查看）", "Requires header Authorization: Bearer <API_Token>")}
          </small>
        </div>
      </div>

      <div class="proto-table-scroll">
        <table class="http-proto-table">
          <thead>
            <tr>
              <th>{tr("功能说明", "Action")}</th>
              <th>{tr("方法与路径", "Method & Path")}</th>
              <th>{tr("请求体 JSON 示例", "Request Body JSON")}</th>
              <th>{tr("返回字段说明", "Response Fields")}</th>
              <th>{tr("快捷操作", "Operations")}</th>
            </tr>
          </thead>
          <tbody>
            {docs.map((doc) => {
              const bodyText = doc.body ? JSON.stringify(doc.body) : "—";
              const curlText = buildCurlCommand(effectiveBase, doc, props.apiToken, props.openPortApi);
              return (
                <tr key={doc.id}>
                  <td class="http-col-title">{doc.title}</td>
                  <td class="mono http-col-path">
                    <span class={`http-method method-${doc.method.toLowerCase()}`}>{doc.method}</span>
                    <code>{doc.path}</code>
                  </td>
                  <td class="mono http-col-body">
                    <code>{bodyText}</code>
                  </td>
                  <td class="mono http-col-resp">{doc.responseHint}</td>
                  <td class="http-col-ops">
                    <button
                      type="button"
                      class="hub-btn tiny primary"
                      disabled={runningId !== ""}
                      onClick={() => void tryEndpoint(doc)}
                    >
                      {runningId === doc.id ? "…" : tr("试发", "Run")}
                    </button>
                    {doc.body && (
                      <button
                        type="button"
                        class="hub-btn tiny"
                        onClick={() => void copy(`${doc.id}_json`, bodyText)}
                      >
                        {copiedKey === `${doc.id}_json` ? tr("已复制", "Copied") : "JSON"}
                      </button>
                    )}
                    <button
                      type="button"
                      class="hub-btn tiny"
                      onClick={() => void copy(`${doc.id}_curl`, curlText)}
                    >
                      {copiedKey === `${doc.id}_curl` ? tr("已复制", "Copied") : "curl"}
                    </button>
                  </td>
                </tr>
              );
            })}
          </tbody>
        </table>
      </div>

      {testResult && (
        <div class={`bench-test-result mono ${testResult.ok ? "ok" : "error"}`}>
          {testResult.text}
        </div>
      )}
    </section>
  );
}
