import { defineConfig } from "vite";
import vue from "@vitejs/plugin-vue";
import { liquidGlassBudget } from "./scripts/liquidGlassBudget";

export default defineConfig({
  plugins: [liquidGlassBudget(), vue()],
  optimizeDeps: {
    exclude: ["liquid-gl"],
  },
  server: {
    port: 5173,
    proxy: {
      "/api": {
        target: "http://127.0.0.1:8080",
        changeOrigin: true,
      },
    },
  },
});
