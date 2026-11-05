import { defineConfig } from "vitest/config";
import vue from "@vitejs/plugin-vue";
import { liquidGlassBudget } from "./scripts/liquidGlassBudget";

export default defineConfig({
  plugins: [liquidGlassBudget(), vue()],
  optimizeDeps: { exclude: ["liquid-gl"] },
  server: { host: "0.0.0.0", port: 5173, strictPort: true, allowedHosts: ["www.edgesense.com"] },
  build: { target: "es2022" },
  test: { include: ["tests/unit/**/*.test.ts"] },
});
