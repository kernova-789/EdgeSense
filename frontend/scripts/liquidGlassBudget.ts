import { fileURLToPath } from "node:url";
import type { Plugin } from "vite";

/**
 * liquid-gl 3.0.0's public `resolution` only scales its backdrop snapshot while
 * internal GPU framebuffers hard-code a 2x DPR cap. Patch all 11 DPR sites at
 * build time so the optical shader strictly honors EdgeSense's <= 0.5x / 524K px
 * GPU budget without altering native browser DPR or touching node_modules.
 */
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
      ) {
        this.error(
          "liquid-gl upstream changed: review scripts/liquidGlassBudget.ts before upgrading.",
        );
      }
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
