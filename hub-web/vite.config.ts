import preact from "@preact/preset-vite";
import { defineConfig } from "vite";

export default defineConfig({
  plugins: [preact()],
  server: {
    port: 5174,
    proxy: {
      "/api": "http://127.0.0.1:8780",
      "/ws": { target: "ws://127.0.0.1:8780", ws: true },
    },
  },
  build: {
    target: "es2022",
    cssCodeSplit: false,
    assetsInlineLimit: 4096,
    // three.js is split into the lazy board3d chunk (~135 KB gzip).
    chunkSizeWarningLimit: 600,
  },
});
