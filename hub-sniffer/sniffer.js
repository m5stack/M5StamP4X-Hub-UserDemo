/* StamP4X Hub Device Sniffer (GitHub Pages + Electron compatible). */
(() => {
  const isElectron = Boolean(window.sniffer);
  const isHttps = location.protocol === "https:";
  let lang = (localStorage.getItem("sniffer.lang") || (navigator.language.startsWith("zh") ? "zh" : "en")) === "en" ? "en" : "zh";
  const devices = new Map();
  let serialPort = null;
  let serialReader = null;
  let serialStopping = false;

  const I18N = {
    zh: {
      title: "StamP4X Hub 设备嗅探工具",
      subtitle: "域名与局域网设备发现 · Device Sniffer",
      discovered: "已发现的设备",
      serialBtn: "USB 串口嗅探",
      serialStop: "停止串口嗅探",
      scanBtn: "扫描网段",
      scanning: "扫描中…",
      empty: "尚未发现设备。插上 USB-C 后点击「USB 串口嗅探」可直接读取设备的 mDNS 域名与 IP；或在下方输入域名 / 网段进行探测。",
      manualTitle: "域名 / IP 直连与探测",
      hostLabel: "设备域名或 IP",
      openBtn: "打开设备页面",
      probeBtn: "探测信息",
      subnetLabel: "自定义网段扫描前缀（如 192.168.0）",
      subnetBtn: "扫描该网段 (1–254)",
      apBtn: "直连 AP (192.168.4.1)",
      logTitle: "嗅探日志",
      clearBtn: "清空",
      openIp: "打开 IP",
      openMdns: "打开域名",
      count: (n) => (n ? `${n} 台设备` : ""),
      httpsNote: "当前运行在 HTTPS（如 github.io）下，浏览器会拦截页面向局域网 HTTP 设备的直接扫描请求。请优先使用「USB 串口嗅探」自动获取设备域名/IP，再点击「打开域名 / 打开 IP」跳转。",
      noWebSerial: "当前浏览器不支持 Web Serial，请使用最新版 Chrome 或 Edge。",
      invalidHost: "请输入有效的 IP 地址或 mDNS 域名。",
      probing: (h) => `正在探测 http://${h}/api/v1/info …`,
      probeOk: (h) => `已发现 StamP4X Hub：${h}`,
      probeFail: (h) => `未能访问 ${h}（可能跨网段或被浏览器 HTTPS 混合内容拦截，可直接点击「打开设备页面」尝试跳转）。`,
      sources: { serial: "USB 串口", mdns: "mDNS", udp: "UDP 广播", scan: "网段扫描", probe: "手动探测" },
    },
    en: {
      title: "StamP4X Hub Device Sniffer",
      subtitle: "Domain & LAN Device Discovery",
      discovered: "Discovered Devices",
      serialBtn: "USB Serial Sniff",
      serialStop: "Stop Serial Sniff",
      scanBtn: "Scan Subnet",
      scanning: "Scanning…",
      empty: "No devices discovered yet. Connect via USB-C and click 'USB Serial Sniff' to read the device mDNS domain & IP, or probe a host/subnet below.",
      manualTitle: "Domain / IP Direct Connect & Probe",
      hostLabel: "Device domain or IP",
      openBtn: "Open Console",
      probeBtn: "Probe Info",
      subnetLabel: "Custom /24 subnet prefix (e.g. 192.168.0)",
      subnetBtn: "Scan Subnet (1–254)",
      apBtn: "Open AP (192.168.4.1)",
      logTitle: "Sniffer Log",
      clearBtn: "Clear",
      openIp: "Open IP",
      openMdns: "Open Domain",
      count: (n) => (n ? `${n} device${n === 1 ? "" : "s"}` : ""),
      httpsNote: "Running over HTTPS (e.g. github.io): browsers block direct HTTP LAN scans due to mixed-content rules. Use 'USB Serial Sniff' to read the device domain/IP, then click 'Open Domain' or 'Open IP'.",
      noWebSerial: "Web Serial is not supported in this browser. Please use Chrome or Edge.",
      invalidHost: "Please enter a valid IP address or mDNS domain.",
      probing: (h) => `Probing http://${h}/api/v1/info …`,
      probeOk: (h) => `Found StamP4X Hub at ${h}`,
      probeFail: (h) => `Could not reach ${h} (different subnet or blocked by HTTPS mixed-content; try 'Open Console' directly).`,
      sources: { serial: "USB Serial", mdns: "mDNS", udp: "UDP Broadcast", scan: "Subnet Scan", probe: "Manual Probe" },
    },
  };

  const $ = (sel) => document.querySelector(sel);
  const listEl = $("#list");
  const emptyEl = $("#empty");
  const statusEl = $("#status");
  const logEl = $("#log");
  const serialBtn = $("#serial-btn");
  const scanBtn = $("#scan-btn");
  const httpsNote = $("#https-note");
  const modeBadge = $("#mode-badge");

  function t(key) {
    return I18N[lang][key];
  }

  function appendLog(msg) {
    const stamp = new Date().toLocaleTimeString(lang === "zh" ? "zh-CN" : "en-US", { hour12: false });
    logEl.textContent = `[${stamp}] ${msg}\n` + logEl.textContent.slice(0, 6000);
  }

  function applyLang() {
    document.documentElement.lang = lang === "zh" ? "zh-CN" : "en";
    document.title = t("title");
    document.querySelectorAll("[data-i18n]").forEach((node) => {
      const key = node.getAttribute("data-i18n");
      if (key && typeof t(key) === "string") node.textContent = t(key);
    });
    serialBtn.textContent = serialPort ? t("serialStop") : t("serialBtn");
    $("#lang-zh").classList.toggle("active", lang === "zh");
    $("#lang-en").classList.toggle("active", lang === "en");
    if (isHttps && !isElectron) {
      httpsNote.hidden = false;
      httpsNote.textContent = t("httpsNote");
    } else {
      httpsNote.hidden = true;
    }
    render();
  }

  function validHost(host) {
    return typeof host === "string" && /^(?:\d{1,3}(?:\.\d{1,3}){3}|[a-z0-9]([a-z0-9-]*[a-z0-9])?(?:\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)*)$/i.test(host);
  }

  function openTarget(host) {
    const clean = String(host || "").trim().replace(/^https?:\/\//i, "").replace(/\/.*$/, "");
    if (!validHost(clean)) {
      statusEl.textContent = t("invalidHost");
      return;
    }
    if (isElectron) {
      window.sniffer.openDevice(clean).catch((err) => { statusEl.textContent = err.message; });
    } else {
      window.open(`http://${clean}/`, "_blank", "noopener");
    }
  }

  function remember(dev) {
    if (!dev || (!dev.ip && !dev.mdns)) return;
    const key = dev.mac || dev.mdns || dev.ip;
    const prev = devices.get(key) || {};
    devices.set(key, { ...prev, ...dev, seen: Date.now() });
    render();
  }

  function render() {
    const items = [...devices.values()].sort((a, b) => (b.seen || 0) - (a.seen || 0));
    $("#count").textContent = t("count")(items.length);
    emptyEl.hidden = items.length > 0;
    listEl.replaceChildren();
    for (const dev of items) {
      const row = document.createElement("div");
      row.className = "device";
      const info = document.createElement("div");
      info.className = "device-info";
      const title = document.createElement("strong");
      title.textContent = dev.name || dev.mdns || "M5StamP4X Hub";
      const detail = document.createElement("div");
      detail.className = "detail mono";
      detail.textContent = [
        dev.mdns,
        dev.ip,
        dev.ap && dev.ap !== "-" ? `AP ${dev.ap}` : "",
        dev.mac,
        dev.firmware ? `v${dev.firmware}` : "",
        t("sources")[dev.source] || dev.source,
      ].filter(Boolean).join(" · ");
      info.append(title, detail);

      const actions = document.createElement("div");
      actions.className = "row";
      if (dev.mdns) {
        const bMdns = document.createElement("button");
        bMdns.type = "button";
        bMdns.className = "primary";
        bMdns.textContent = t("openMdns");
        bMdns.onclick = () => openTarget(dev.mdns);
        actions.append(bMdns);
      }
      if (dev.ip && dev.ip !== "0.0.0.0") {
        const bIp = document.createElement("button");
        bIp.type = "button";
        bIp.className = dev.mdns ? "" : "primary";
        bIp.textContent = t("openIp");
        bIp.onclick = () => openTarget(dev.ip);
        actions.append(bIp);
      }
      row.append(info, actions);
      listEl.append(row);
    }
  }

  async function probeHost(host, source = "probe") {
    const clean = String(host || "").trim().replace(/^https?:\/\//i, "").replace(/\/.*$/, "");
    if (!validHost(clean)) return false;
    try {
      const res = await fetch(`http://${clean}/api/v1/info`, { signal: AbortSignal.timeout(800), mode: "cors" });
      if (!res.ok) return false;
      const json = await res.json();
      if (json.sku === "C163" || json.product === "M5StamP4X Hub") {
        const eth = (json.network?.transports || []).find((x) => x.name === "ethernet" && x.ip && x.ip !== "0.0.0.0");
        const ap = (json.network?.transports || []).find((x) => x.name === "wifi_ap" && x.started);
        remember({
          name: json.product,
          ip: eth?.ip || (/\d+\.\d+\.\d+\.\d+/.test(clean) ? clean : ""),
          ap: ap?.ip || "",
          mdns: json.network?.mdns || "",
          mac: json.network?.mac || "",
          firmware: json.firmware || "",
          source,
        });
        appendLog(`${t("probeOk")(clean)} (${json.network?.mdns || clean})`);
        return true;
      }
    } catch {
      // Unreachable or blocked by browser mixed-content policy.
    }
    return false;
  }

  async function scanPrefix(prefix) {
    const parts = prefix.trim().split(".");
    if (parts.length !== 3 || parts.some((p) => !/^\d+$/.test(p) || Number(p) > 255)) {
      statusEl.textContent = t("invalidHost");
      return;
    }
    appendLog(`Scanning ${prefix}.1–254 …`);
    const hosts = Array.from({ length: 254 }, (_, i) => `${prefix}.${i + 1}`);
    const concurrency = 24;
    let cursor = 0;
    let found = 0;
    async function worker() {
      while (cursor < hosts.length) {
        const ip = hosts[cursor++];
        if (await probeHost(ip, "scan")) found++;
      }
    }
    await Promise.all(Array.from({ length: concurrency }, worker));
    appendLog(`Scan ${prefix}.0/24 finished: ${found} hub(s)`);
  }

  function parseSerialLine(line) {
    if (!line.includes("HUB_NET_READY")) return;
    const mac = /mac=([0-9a-f:]+)/i.exec(line)?.[1] || "";
    const eth = /eth=([0-9.]+)/.exec(line)?.[1] || "";
    const ap = /ap=([0-9.-]+)/.exec(line)?.[1] || "";
    const mdns = /mdns=([^\s]+)/.exec(line)?.[1] || "";
    const ip = eth && eth !== "0.0.0.0" ? eth : (ap && ap !== "-" ? ap : "");
    if (ip || mdns) {
      remember({ name: "M5StamP4X Hub", ip, ap, mdns, mac, source: "serial" });
      appendLog(`HUB_NET_READY → ${mdns || "-"} / ${ip || "-"}`);
    }
  }

  async function toggleSerial() {
    if (serialPort) {
      serialStopping = true;
      try { await serialReader?.cancel(); } catch { /* ignore */ }
      try { await serialPort.close(); } catch { /* ignore */ }
      serialPort = null;
      serialReader = null;
      serialBtn.textContent = t("serialBtn");
      appendLog("Serial sniffer stopped");
      return;
    }
    if (!("serial" in navigator)) {
      statusEl.textContent = t("noWebSerial");
      return;
    }
    try {
      serialStopping = false;
      serialPort = await navigator.serial.requestPort();
      await serialPort.open({ baudRate: 115200 });
      try { await serialPort.setSignals({ dataTerminalReady: false, requestToSend: false }); } catch { /* ignore */ }
      serialBtn.textContent = t("serialStop");
      appendLog("Serial connected (115200 bps), waiting for HUB_NET_READY …");
      const decoder = new TextDecoderStream();
      serialPort.readable.pipeTo(decoder.writable).catch(() => undefined);
      serialReader = decoder.readable.getReader();
      let buf = "";
      while (!serialStopping) {
        const { value, done } = await serialReader.read();
        if (done) break;
        buf += value;
        const lines = buf.split(/\r?\n/);
        buf = lines.pop() || "";
        for (const line of lines) parseSerialLine(line);
      }
    } catch (err) {
      if (err && err.name !== "NotFoundError") appendLog(`Serial error: ${err.message}`);
    } finally {
      serialPort = null;
      serialReader = null;
      serialBtn.textContent = t("serialBtn");
    }
  }

  modeBadge.textContent = isElectron ? "Desktop + Web" : (isHttps ? "GitHub Pages (HTTPS)" : "Web (HTTP)");
  if (isElectron) {
    window.sniffer.onDevices((list) => {
      for (const dev of list) remember(dev);
    });
  }

  serialBtn.onclick = () => void toggleSerial();
  scanBtn.onclick = async () => {
    scanBtn.disabled = true;
    scanBtn.textContent = t("scanning");
    try {
      if (isElectron) {
        const list = await window.sniffer.scan();
        for (const dev of list) remember(dev);
      } else {
        await scanPrefix($("#subnet-input").value);
      }
    } finally {
      scanBtn.disabled = false;
      scanBtn.textContent = t("scanBtn");
    }
  };

  $("#manual").onsubmit = (e) => {
    e.preventDefault();
    statusEl.textContent = "";
    openTarget($("#host-input").value);
  };
  $("#probe-btn").onclick = async () => {
    const host = $("#host-input").value.trim();
    statusEl.textContent = t("probing")(host);
    const ok = await probeHost(host, "probe");
    statusEl.textContent = ok ? t("probeOk")(host) : t("probeFail")(host);
  };
  $("#subnet-form").onsubmit = async (e) => {
    e.preventDefault();
    const btn = $("#subnet-btn");
    btn.disabled = true;
    try { await scanPrefix($("#subnet-input").value); } finally { btn.disabled = false; }
  };
  $("#ap-btn").onclick = () => openTarget("192.168.4.1");
  $("#clear-log").onclick = () => { logEl.textContent = ""; };
  $("#lang-zh").onclick = () => { lang = "zh"; localStorage.setItem("sniffer.lang", lang); applyLang(); };
  $("#lang-en").onclick = () => { lang = "en"; localStorage.setItem("sniffer.lang", lang); applyLang(); };

  applyLang();
})();
