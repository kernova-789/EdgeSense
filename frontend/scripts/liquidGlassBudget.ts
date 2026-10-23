import { fileURLToPath } from "node:url";
import type { Plugin } from "vite";

/** liquid-gl 3.0.0's public `resolution` controls the wallpaper snapshot only.
 * Its GPU framebuffers and live content hard-code a 2x DPR cap independently.
 * Keep their coordinate systems consistent by replacing all eleven DPR sites
 * with the same budget. Do this at build time, never by changing browser DPR
 * or editing node_modules. Fail loudly when an upstream change needs review. */
export function liquidGlassBudget(): Plugin {
  const budget = fileURLToPath(
    new URL("../src/liquid-glass/renderBudget.ts", import.meta.url),
  );
  return {
    name: "edgesense-liquid-gl-budget",
    enforce: "pre",
    transform(source, id) {
      if (!id.split("?")[0]!.endsWith("/liquid-gl/liquidGL.js")) return;
      const dpr = "Math.min(2, window.devicePixelRatio || 1)";
      const content = "this.renderer.backend.maxTextureSize /";
      if (
        !source.includes("Version: v3.0.0") ||
        source.split(dpr).length - 1 !== 11 ||
        source.split(content).length - 1 !== 1
      )
        this.error(
          "LiquidGL changed: review the EdgeSense render budget adapter.",
        );
      return {
        code:
          `import { glassPixelRatio as __edgeGlassDpr, contentPixelRatio as __edgeContentDpr } from ${JSON.stringify(budget)};\n` +
          source
            .replaceAll(dpr, "__edgeGlassDpr()")
            .replace(
              content,
              "__edgeContentDpr(rect.width, rect.height),\n        " + content,
            ),
        map: null,
      };
    },
  };
}
