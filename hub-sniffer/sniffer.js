/* StamP4X Hub Finder - static GitHub Pages page and Electron renderer. */
(() => {
  "use strict";

  const isElectron = Boolean(window.sniffer);
  const MAX_SCAN_PREFIXES = 3;
  const SCAN_TIMEOUT = 800;
  const CONCURRENCY = 24;
  const GATEWAY_PREFIXES = [
    "192.168.0", "192.168.1", "192.168.2", "192.168.3", "192.168.5",
    "192.168.8", "192.168.10", "192.168.31", "192.168.50", "192.168.100",
    "192.168.123", "10.0.0", "10.0.1", "10.1.1", "10.10.10", "172.16.0",
    "172.20.10",
  ];

  function storageGet(key) {
    try { return localStorage.getItem(key); } catch { return null; }
  }

  function storageSet(key, value) {
    try { localStorage.setItem(key, value); } catch { /* Storage can be disabled. */ }
  }

  const savedLang = storageGet("sniffer.lang");
  let lang = (savedLang || (String(navigator.language || "").startsWith("zh") ? "zh" : "en")) === "en" ? "en" : "zh";

  const I18N = {
    zh: {
      language: "语言",
      product: "StamP4X Hub 查找工具",
      langZh: "中文",
      langEn: "EN",
      cardTitle: "查找设备",
      intro: "把 Hub 和电脑接到同一个网络，然后点击开始查找。",
      findDevices: "开始查找",
      findUsb: "通过 USB 查找",
      manualTitle: "手动输入地址",
      manualPlaceholder: "192.168.1.50、stamp4x-hub-xxxx.local 或 192.168.1",
      go: "连接",
      logTitle: "日志",
      clear: "清空",
      footerLead: "已连上 Hub 的 Wi-Fi 热点？直接打开",
      detecting: "正在识别网段…",
      scanningPrefix: (prefix, done, total) => `正在扫描 ${prefix}.x（${done}/${total}）`,
      scanProgressLabel: "网段扫描进度",
      found: (n) => `找到 ${n} 台设备`,
      notFound: "未找到设备。",
      noWebSerial: "当前浏览器不支持 Web Serial，请使用最新版 Chrome 或 Edge。",
      invalidHost: "请输入有效的 IP 地址、mDNS 域名或网段。",
      open: "打开",
      probing: (host) => `正在连接 ${host}…`,
      probeOk: (host) => `已找到 ${host}`,
      probeFail: (host) => `无法访问 ${host}`,
      openAnyway: "仍然打开",
      serialConnected: (n) => `USB 串口已连接（${n}）`,
      serialError: (message) => `USB 串口错误：${message}`,
      scanError: (message) => `查找失败：${message}`,
      openError: (message) => `无法打开设备：${message}`,
      openDevice: (name) => `打开 ${name}`,
      ethernet: "以太网",
      wifiSta: "Wi-Fi",
      wifiAp: "AP",
      ipLabel: "IP",
      fallbackWarning: "未能识别当前网段，已尝试常见网段；可在「手动输入地址」中填写网段",
      emptyPermission: "浏览器已允许本页访问本地网络（地址栏左侧的站点设置）",
      emptyNetwork: "电脑和 Hub 连在同一个路由器",
      emptyUsb: "也可以用 USB 线连接后点「通过 USB 查找」",
      logDetected: (list) => `候选网段：${list.join("、")}`,
      logScanStart: (prefix) => `扫描 ${prefix}.1–254…`,
      logScanDone: (prefix, n) => `${prefix}.0/24 扫描完成：${n} 台 Hub`,
      logProbeOk: (host) => `发现 Hub：${host}`,
      logSerialConnected: (n) => `USB 串口已连接（${n}），等待 HUB_NET_READY…`,
      logSerialReady: (mdns, ip) => `HUB_NET_READY：${mdns} / ${ip}`,
      logSerialError: (message) => `USB 串口错误：${message}`,
    },
    en: {
      language: "Language",
      product: "StamP4X Hub Finder",
      langZh: "中文",
      langEn: "EN",
      cardTitle: "Find devices",
      intro: "Connect the Hub and this computer to the same network, then start.",
      findDevices: "Find devices",
      findUsb: "Find via USB",
      manualTitle: "Enter address",
      manualPlaceholder: "192.168.1.50, stamp4x-hub-xxxx.local, or 192.168.1",
      go: "Go",
      logTitle: "Log",
      clear: "Clear",
      footerLead: "On the Hub's Wi-Fi hotspot? Open",
      detecting: "Detecting the network…",
      scanningPrefix: (prefix, done, total) => `Scanning ${prefix}.x (${done}/${total})`,
      scanProgressLabel: "Subnet scan progress",
      found: (n) => `Found ${n} device${n === 1 ? "" : "s"}`,
      notFound: "No devices found.",
      noWebSerial: "This browser does not support Web Serial. Use a current version of Chrome or Edge.",
      invalidHost: "Enter a valid IP address, mDNS name, or subnet.",
      open: "Open",
      probing: (host) => `Connecting to ${host}…`,
      probeOk: (host) => `Found ${host}`,
      probeFail: (host) => `Could not reach ${host}`,
      openAnyway: "Open anyway",
      serialConnected: (n) => `USB serial connected (${n})`,
      serialError: (message) => `USB serial error: ${message}`,
      scanError: (message) => `Search failed: ${message}`,
      openError: (message) => `Could not open device: ${message}`,
      openDevice: (name) => `Open ${name}`,
      ethernet: "Ethernet",
      wifiSta: "Wi-Fi",
      wifiAp: "AP",
      ipLabel: "IP",
      fallbackWarning: "Could not identify the current subnet; common subnets were tried. Enter one under “Enter address”.",
      emptyPermission: "The browser has allowed this page to access the local network (site settings beside the address bar)",
      emptyNetwork: "This computer and the Hub are connected to the same router",
      emptyUsb: "You can also connect a USB cable and select “Find via USB”",
      logDetected: (list) => `Candidate subnets: ${list.join(", ")}`,
      logScanStart: (prefix) => `Scanning ${prefix}.1–254…`,
      logScanDone: (prefix, n) => `${prefix}.0/24 complete: ${n} Hub(s)`,
      logProbeOk: (host) => `Hub found: ${host}`,
      logSerialConnected: (n) => `USB serial connected (${n}), waiting for HUB_NET_READY…`,
      logSerialReady: (mdns, ip) => `HUB_NET_READY: ${mdns} / ${ip}`,
      logSerialError: (message) => `USB serial error: ${message}`,
    },
  };

  const $ = (selector) => document.querySelector(selector);
  const listEl = $("#list");
  const emptyEl = $("#empty");
  const statusEl = $("#status");
  const statusDot = $("#status-dot");
  const statusText = $("#status-text");
  const statusLink = $("#status-link");
  const progressEl = $("#progress");
  const progressBar = $("#progress-bar");
  const scanBtn = $("#scan-btn");
  const serialBtn = $("#serial-btn");
  const manualGo = $("#manual-go");
  const hostInput = $("#host-input");
  const logEl = $("#log");

  const devices = new Map();
  const serialPrefixes = [];
  const openPorts = new Set();
  let scanning = false;
  let probing = false;
  let searchFinished = false;
  let statusSpec = null;

  function t(key, ...args) {
    const value = I18N[lang][key];
    return typeof value === "function" ? value(...args) : value;
  }

  function appendLog(message) {
    const stamp = new Date().toLocaleTimeString(lang === "zh" ? "zh-CN" : "en-US", { hour12: false });
    logEl.textContent = `[${stamp}] ${message}\n${logEl.textContent}`.slice(0, 8000);
  }

  function showStatus(key, args = [], tone = "idle", linkHost = "") {
    statusSpec = { key, args, tone, linkHost };
    renderStatus();
  }

  function hideStatus() {
    statusSpec = null;
    renderStatus();
  }

  function renderStatus() {
    statusEl.hidden = !statusSpec;
    if (!statusSpec) return;
    statusText.textContent = t(statusSpec.key, ...statusSpec.args);
    statusDot.dataset.tone = statusSpec.tone;
    statusLink.hidden = !statusSpec.linkHost;
    if (statusSpec.linkHost) {
      statusLink.textContent = t("openAnyway");
      statusLink.onclick = () => openTarget(statusSpec.linkHost);
    } else {
      statusLink.onclick = null;
    }
  }

  function setProgress(done = 0, total = 254) {
    progressEl.hidden = false;
    progressEl.setAttribute("aria-valuemax", String(total));
    progressEl.setAttribute("aria-valuenow", String(done));
    progressEl.setAttribute("aria-label", t("scanProgressLabel"));
    progressBar.style.width = `${total ? Math.min(100, (done / total) * 100) : 0}%`;
  }

  function hideProgress() {
    progressEl.hidden = true;
    progressBar.style.width = "0";
  }

  function syncControls() {
    scanBtn.disabled = scanning || probing;
    scanBtn.setAttribute("aria-busy", scanning ? "true" : "false");
    manualGo.disabled = scanning || probing;
    hostInput.disabled = probing;
  }

  function isValidIpv4(value) {
    const parts = String(value || "").split(".");
    return parts.length === 4 && parts.every((part) => /^\d{1,3}$/.test(part) && Number(part) <= 255);
  }

  function cleanIp(value) {
    const ip = String(value || "").trim();
    return isValidIpv4(ip) && ip !== "0.0.0.0" ? ip : "";
  }

  function cleanPrefix(value) {
    const prefix = String(value || "").trim();
    return /^\d{1,3}\.\d{1,3}\.\d{1,3}$/.test(prefix) && prefix.split(".").every((part) => Number(part) <= 255)
      ? prefix
      : "";
  }

  function validHost(host) {
    const value = String(host || "").trim();
    if (!value || value.length > 253) return false;
    if (/^\d+(?:\.\d+){3}$/.test(value)) return isValidIpv4(value);
    return /^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]*[a-z0-9])?)*$/i.test(value);
  }

  function normalizeHost(raw) {
    return String(raw || "").trim().replace(/^https?:\/\//i, "").replace(/\/.*$/, "");
  }

  function isPrivateIpv4(ip) {
    if (!isValidIpv4(ip)) return false;
    const [a, b] = ip.split(".").map(Number);
    return a === 10 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168);
  }

  function prefixOf(ip) {
    const clean = cleanIp(ip);
    return clean ? clean.split(".").slice(0, 3).join(".") : "";
  }

  // Every Hub's own hotspot is 192.168.4.1, so AP addresses never identify a device.
  function matchIps(d) {
    return deviceIps(d).filter((ip) => ip !== cleanIp(d.ap) && !ip.startsWith("192.168.4."));
  }

  function deviceIps(dev) {
    return [...new Set([dev.eth, dev.sta, dev.ap, dev.answeredIp, dev.ip].map(cleanIp).filter(Boolean))];
  }

  function bestIp(dev) {
    return cleanIp(dev.eth) || cleanIp(dev.sta) || cleanIp(dev.ap) || cleanIp(dev.answeredIp) || cleanIp(dev.ip);
  }

  function sameText(a, b) {
    return Boolean(a && b && String(a).replace(/\.$/, "").toLowerCase() === String(b).replace(/\.$/, "").toLowerCase());
  }

  function sameMac(a, b) {
    return Boolean(a && b && String(a).toLowerCase() === String(b).toLowerCase());
  }

  function normalizeDevice(input) {
    if (!input || typeof input !== "object") return null;
    const network = input.network && typeof input.network === "object" ? input.network : {};
    const transports = Array.isArray(network.transports) ? network.transports : (Array.isArray(input.transports) ? input.transports : []);
    const transportIp = (name) => {
      const item = transports.find((entry) => entry && entry.name === name);
      return cleanIp(item && item.ip);
    };
    const mdns = String(input.mdns || network.mdns || "").trim().replace(/\.$/, "");
    const hostname = String(input.hostname || network.hostname || "").trim();
    const ip = cleanIp(input.ip);
    const dev = {
      name: String(input.name || input.product || "StamP4X Hub"),
      hostname,
      mdns,
      mac: String(input.mac || network.mac || "").trim().toLowerCase(),
      eth: cleanIp(input.eth) || transportIp("ethernet"),
      sta: cleanIp(input.sta) || transportIp("wifi_sta"),
      ap: cleanIp(input.ap) || transportIp("wifi_ap"),
      answeredIp: cleanIp(input.answeredIp) || ip,
      firmware: String(input.firmware || "").trim(),
      source: String(input.source || ""),
      seen: Number(input.seen) || Date.now(),
    };
    return dev.mdns || dev.hostname || deviceIps(dev).length ? dev : null;
  }

  function mergeDevice(base, update) {
    const merged = { ...base };
    for (const [key, value] of Object.entries(update)) {
      if (value !== undefined && value !== null && value !== "") merged[key] = value;
    }
    return merged;
  }

  function readStoredPrefixes() {
    try {
      const parsed = JSON.parse(storageGet("sniffer.prefixes") || "[]");
      return Array.isArray(parsed) ? parsed.map(cleanPrefix).filter(Boolean) : [];
    } catch {
      return [];
    }
  }

  function rememberPrefixes(prefixes) {
    const incoming = [...new Set(prefixes.map(cleanPrefix).filter(Boolean))];
    if (!incoming.length) return;
    const next = [...incoming, ...readStoredPrefixes().filter((prefix) => !incoming.includes(prefix))].slice(0, 4);
    storageSet("sniffer.prefixes", JSON.stringify(next));
  }

  function remember(input) {
    const dev = normalizeDevice(input);
    if (!dev) return;
    const nextIps = matchIps(dev);
    const matches = [];
    for (const [key, item] of devices) {
      const sharesIp = nextIps.some((ip) => matchIps(item).includes(ip));
      if (sameMac(dev.mac, item.mac) || sameText(dev.mdns, item.mdns) || sharesIp) matches.push(key);
    }
    let merged = {};
    for (const key of matches) merged = mergeDevice(merged, devices.get(key));
    merged = mergeDevice(merged, dev);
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
    rememberPrefixes(matchIps(dev).map(prefixOf).filter(Boolean));
    render();
  }

  function displayName(dev) {
    return String(dev.hostname || dev.mdns || "").replace(/\.local$/i, "") || "StamP4X Hub";
  }

  function displayMeta(dev) {
    const parts = [];
    if (cleanIp(dev.eth)) parts.push(`${t("ethernet")} ${dev.eth}`);
    if (cleanIp(dev.sta)) parts.push(`${t("wifiSta")} ${dev.sta}`);
    // The hotspot address (192.168.4.1) is the same on every Hub; the footer link covers it.
    const ip = bestIp(dev);
    if (ip && !parts.some((part) => part.endsWith(` ${ip}`))) parts.push(`${t("ipLabel")} ${ip}`);
    if (dev.firmware) parts.push(dev.firmware.startsWith("v") ? dev.firmware : `v${dev.firmware}`);
    return parts.join(" · ");
  }

  function renderEmpty() {
    const show = searchFinished && devices.size === 0;
    emptyEl.hidden = !show;
    if (!show) {
      emptyEl.replaceChildren();
      return;
    }
    const list = document.createElement("ul");
    for (const key of ["emptyPermission", "emptyNetwork", "emptyUsb"]) {
      const item = document.createElement("li");
      item.textContent = t(key);
      list.append(item);
    }
    emptyEl.replaceChildren(list);
  }

  function render() {
    listEl.replaceChildren();
    const items = [...devices.values()].sort((a, b) => (b.seen || 0) - (a.seen || 0));
    for (const dev of items) {
      const row = document.createElement("div");
      row.className = "device-row";
      const info = document.createElement("div");
      info.className = "device-info";
      const title = document.createElement("div");
      title.className = "device-title";
      title.textContent = displayName(dev);
      const meta = document.createElement("div");
      meta.className = "device-meta";
      meta.textContent = displayMeta(dev);
      info.append(title, meta);

      const actions = document.createElement("div");
      actions.className = "device-actions";
      const ip = bestIp(dev);
      if (ip) {
        const open = document.createElement("button");
        open.type = "button";
        open.className = "primary";
        open.textContent = t("open");
        open.setAttribute("aria-label", t("openDevice", displayName(dev)));
        open.addEventListener("click", () => openTarget(ip));
        actions.append(open);
      }
      if (dev.mdns) {
        const local = document.createElement("a");
        local.className = "text-link";
        local.href = `http://${dev.mdns}/`;
        local.target = "_blank";
        local.rel = "noopener";
        local.textContent = dev.mdns;
        local.addEventListener("click", (event) => {
          event.preventDefault();
          openTarget(dev.mdns);
        });
        actions.append(local);
      }
      row.append(info, actions);
      listEl.append(row);
    }
    renderEmpty();
  }

  function openTarget(host) {
    const clean = normalizeHost(host);
    if (!validHost(clean)) {
      showStatus("invalidHost", [], "error");
      return;
    }
    if (isElectron) {
      window.sniffer.openDevice(clean).catch((error) => showStatus("openError", [error.message], "error"));
    } else {
      window.open(`http://${clean}/`, "_blank", "noopener");
    }
  }

  function isHubInfo(json) {
    return Boolean(json && (json.sku === "C163" || json.product === "M5StamP4X Hub"));
  }

  function deviceFromInfo(json, answeredHost, source) {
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
      answeredIp: cleanIp(answeredHost),
      firmware: json.firmware || "",
      source,
    });
  }

  async function fetchHub(host, source) {
    const clean = normalizeHost(host);
    if (!validHost(clean)) return null;
    try {
      const response = await fetch(`http://${clean}/api/v1/info`, {
        mode: "cors",
        cache: "no-store",
        signal: AbortSignal.timeout(SCAN_TIMEOUT),
      });
      if (!response.ok) return null;
      const json = await response.json();
      if (!isHubInfo(json)) return null;
      const dev = deviceFromInfo(json, clean, source);
      remember(dev);
      appendLog(t("logProbeOk", clean));
      return dev;
    } catch {
      return null;
    }
  }

  async function scanPrefix(prefix) {
    const clean = cleanPrefix(prefix);
    if (!clean) return 0;
    appendLog(t("logScanStart", clean));
    const hosts = Array.from({ length: 254 }, (_, index) => `${clean}.${index + 1}`);
    let cursor = 0;
    let done = 0;
    let found = 0;
    async function worker() {
      while (cursor < hosts.length) {
        const ip = hosts[cursor++];
        if (await fetchHub(ip, "scan")) found += 1;
        done += 1;
        showStatus("scanningPrefix", [clean, done, hosts.length], "working");
        setProgress(done, hosts.length);
      }
    }
    await Promise.all(Array.from({ length: CONCURRENCY }, worker));
    appendLog(t("logScanDone", clean, found));
    return found;
  }

  async function webrtcPrefixes() {
    if (!window.RTCPeerConnection) return [];
    const found = [];
    const pc = new RTCPeerConnection({ iceServers: [] });
    const channel = pc.createDataChannel("prefix-probe");
    const collect = (candidate) => {
      const match = String(candidate.candidate || "").match(/\b(\d{1,3}(?:\.\d{1,3}){3})\b/);
      if (match && isPrivateIpv4(match[1])) {
        const prefix = prefixOf(match[1]);
        if (prefix && !found.includes(prefix)) found.push(prefix);
      }
    };
    await new Promise((resolve) => {
      let finished = false;
      const finish = () => {
        if (finished) return;
        finished = true;
        clearTimeout(timer);
        resolve();
      };
      const timer = setTimeout(finish, 1000);
      pc.addEventListener("icecandidate", (event) => {
        if (event.candidate) collect(event.candidate);
        else finish();
      });
      pc.createOffer()
        .then((offer) => pc.setLocalDescription(offer))
        .catch(finish);
    });
    try { channel.close(); } catch { /* ignore */ }
    pc.close();
    return found;
  }

  async function gatewayPrefixes() {
    const results = await Promise.all(GATEWAY_PREFIXES.map(async (prefix) => {
      try {
        await fetch(`http://${prefix}.1/`, {
          mode: "no-cors",
          cache: "no-store",
          signal: AbortSignal.timeout(1500),
        });
        return prefix;
      } catch {
        return "";
      }
    }));
    return results.filter(Boolean);
  }

  async function detectPrefixes() {
    const candidates = [];
    const add = (prefix) => {
      const clean = cleanPrefix(prefix);
      if (clean && !candidates.includes(clean)) candidates.push(clean);
    };
    serialPrefixes.forEach(add);
    readStoredPrefixes().forEach(add);
    (await webrtcPrefixes()).forEach(add);
    (await gatewayPrefixes()).forEach(add);
    if (candidates.length) {
      appendLog(t("logDetected", candidates));
      return candidates;
    }
    appendLog(t("fallbackWarning"));
    return ["192.168.0", "192.168.1"];
  }

  function setBusy(next) {
    scanning = next;
    syncControls();
  }

  async function runAutoScan() {
    if (scanning || probing) return;
    searchFinished = false;
    hideProgress();
    render();
    setBusy(true);
    showStatus("detecting", [], "working");
    try {
      if (isElectron) {
        const list = await window.sniffer.scan();
        for (const dev of list || []) remember(dev);
      } else {
        const prefixes = (await detectPrefixes()).slice(0, MAX_SCAN_PREFIXES);
        for (const prefix of prefixes) await scanPrefix(prefix);
      }
      searchFinished = true;
      showStatus(devices.size ? "found" : "notFound", [devices.size], devices.size ? "success" : "idle");
    } catch (error) {
      searchFinished = true;
      showStatus("scanError", [error.message], "error");
    } finally {
      hideProgress();
      setBusy(false);
      render();
    }
  }

  async function runManualPrefix(prefix) {
    if (scanning || probing) return;
    searchFinished = false;
    hideProgress();
    render();
    setBusy(true);
    showStatus("scanningPrefix", [prefix, 0, 254], "working");
    try {
      await scanPrefix(prefix);
      searchFinished = true;
      showStatus(devices.size ? "found" : "notFound", [devices.size], devices.size ? "success" : "idle");
    } catch (error) {
      searchFinished = true;
      showStatus("scanError", [error.message], "error");
    } finally {
      hideProgress();
      setBusy(false);
      render();
    }
  }

  async function probeManualHost(host) {
    if (scanning || probing) return;
    probing = true;
    syncControls();
    showStatus("probing", [host], "working");
    try {
      const dev = await fetchHub(host, "probe");
      searchFinished = true;
      if (dev) showStatus("probeOk", [host], "success");
      else showStatus("probeFail", [host], "error", host);
    } catch (error) {
      searchFinished = true;
      showStatus("scanError", [error.message], "error");
    } finally {
      probing = false;
      syncControls();
      render();
    }
  }

  function addSerialPrefixes(dev) {
    for (const ip of matchIps(dev)) {
      const prefix = prefixOf(ip);
      if (prefix && !serialPrefixes.includes(prefix)) serialPrefixes.push(prefix);
    }
  }

  function parseSerialLine(line) {
    if (!line.includes("HUB_NET_READY")) return;
    const field = (name) => {
      const match = new RegExp(`${name}=([^\\s]+)`, "i").exec(line);
      return match && match[1] !== "-" ? match[1] : "";
    };
    const mdns = field("mdns");
    const url = field("url");
    let answeredIp = "";
    try { answeredIp = cleanIp(new URL(url).hostname); } catch { /* No URL in the line. */ }
    const dev = normalizeDevice({
      name: "StamP4X Hub",
      mac: field("mac"),
      eth: cleanIp(field("eth")),
      sta: cleanIp(field("sta")),
      ap: cleanIp(field("ap")),
      answeredIp,
      mdns,
      source: "serial",
    });
    if (!dev) return;
    addSerialPrefixes(dev);
    remember(dev);
    appendLog(t("logSerialReady", mdns || "-", bestIp(dev) || "-"));
  }

  function updateSerialStatus() {
    if (openPorts.size) {
      showStatus("serialConnected", [openPorts.size], "success");
      appendLog(t("logSerialConnected", openPorts.size));
    }
  }

  async function connectSerial() {
    if (!("serial" in navigator)) {
      showStatus("noWebSerial", [], "error");
      return;
    }
    let port;
    try {
      port = await navigator.serial.requestPort();
      await port.open({ baudRate: 115200 });
      openPorts.add(port);
      try { await port.setSignals({ dataTerminalReady: false, requestToSend: false }); } catch { /* Best effort. */ }
      updateSerialStatus();
      const decoder = new TextDecoderStream();
      port.readable.pipeTo(decoder.writable).catch(() => undefined);
      const reader = decoder.readable.getReader();
      let buffer = "";
      while (true) {
        const { value, done } = await reader.read();
        if (done) break;
        buffer += value;
        const lines = buffer.split(/\r?\n/);
        buffer = lines.pop() || "";
        for (const line of lines) parseSerialLine(line);
      }
    } catch (error) {
      if (error && error.name !== "NotFoundError") {
        appendLog(t("logSerialError", error.message));
        if (!scanning && !probing) showStatus("serialError", [error.message], "error");
      }
    } finally {
      if (port) {
        openPorts.delete(port);
        try { await port.close(); } catch { /* Already closed. */ }
      }
    }
  }

  function parseManual(raw) {
    const value = String(raw || "").trim().replace(/^https?:\/\//i, "");
    const cidr = /^(\d{1,3}\.\d{1,3}\.\d{1,3})\.0\/24$/.exec(value);
    if (cidr && cleanPrefix(cidr[1])) return { prefix: cidr[1] };
    if (cleanPrefix(value)) return { prefix: value };
    const host = normalizeHost(value);
    return { host };
  }

  function applyLang() {
    document.documentElement.lang = lang === "zh" ? "zh-CN" : "en";
    document.title = t("product");
    document.querySelectorAll("[data-i18n]").forEach((node) => {
      const key = node.getAttribute("data-i18n");
      if (key && typeof I18N[lang][key] === "string") node.textContent = t(key);
    });
    document.querySelectorAll("[data-i18n-placeholder]").forEach((node) => {
      node.placeholder = t(node.getAttribute("data-i18n-placeholder"));
    });
    document.querySelectorAll("[data-i18n-aria]").forEach((node) => {
      node.setAttribute("aria-label", t(node.getAttribute("data-i18n-aria")));
    });
    $("#lang-zh").classList.toggle("active", lang === "zh");
    $("#lang-en").classList.toggle("active", lang === "en");
    $("#lang-zh").setAttribute("aria-pressed", String(lang === "zh"));
    $("#lang-en").setAttribute("aria-pressed", String(lang === "en"));
    progressEl.setAttribute("aria-label", t("scanProgressLabel"));
    renderStatus();
    render();
  }

  function setLang(next) {
    lang = next;
    storageSet("sniffer.lang", lang);
    applyLang();
  }

  scanBtn.addEventListener("click", () => void runAutoScan());
  serialBtn.addEventListener("click", () => void connectSerial());
  $("#manual").addEventListener("submit", (event) => {
    event.preventDefault();
    const target = parseManual(hostInput.value);
    if (target.prefix) void runManualPrefix(target.prefix);
    else if (validHost(target.host)) void probeManualHost(target.host);
    else showStatus("invalidHost", [], "error");
  });
  $("#clear-log").addEventListener("click", () => { logEl.textContent = ""; });
  $("#ap-link").addEventListener("click", (event) => {
    event.preventDefault();
    openTarget("192.168.4.1");
  });
  $("#lang-zh").addEventListener("click", () => setLang("zh"));
  $("#lang-en").addEventListener("click", () => setLang("en"));

  if (isElectron) {
    window.sniffer.onDevices((list) => {
      for (const dev of list || []) remember(dev);
    });
  }

  syncControls();
  applyLang();
})();
