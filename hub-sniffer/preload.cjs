const { contextBridge, ipcRenderer } = require("electron");

contextBridge.exposeInMainWorld("sniffer", {
  onDevices: (callback) => ipcRenderer.on("devices", (_event, devices) => callback(devices)),
  scan: () => ipcRenderer.invoke("scan"),
  openDevice: (host) => ipcRenderer.invoke("open-device", host),
});
