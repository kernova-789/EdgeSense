import type {
  LiquidContentLayer,
  LiquidGLRenderer,
  LiquidSampleArea,
} from "./types";

export function runningAnimations(
  element: HTMLElement,
  areas?: LiquidSampleArea[],
) {
  return typeof element.getAnimations === "function"
    ? element.getAnimations({ subtree: true }).filter((animation) => {
        const target = (animation.effect as KeyframeEffect | null)?.target;
        const running =
          (animation.playState === "running" || animation.pending) &&
          !target?.closest("[data-liquid-ignore]");
        if (!running || !areas) return running;
        if (!target) return false;
        const bounds = target.getBoundingClientRect();
        // A control may animate natively far below the fixed glass. Repainting
        // the entire long page for every such hover frame cannot affect the
        // optical result. Scroll events recalculate relevance synchronously,
        // so an animation moving into the sampled area becomes live at once.
        return areas.some(
          (area) =>
            bounds.left < area.left + area.width &&
            bounds.right > area.left &&
            bounds.top < area.top + area.height &&
            bounds.bottom > area.top,
        );
      }).length
    : 0;
}

/** Seed animation starts missed before LiquidGL creates a content layer.
 * Leave its live geometry, texture caching and GPU rendering uninterrupted. */
export function synchronizeContentLayers(renderer: LiquidGLRenderer) {
  const prepare = renderer._prepareContentLayers;
  const attached = new Set<LiquidContentLayer>();
  const attach = () => {
    for (const layer of renderer._contentLayers) {
      if (attached.has(layer)) continue;
      layer.animations = runningAnimations(
        layer.el,
        renderer._videoSampleAreas,
      );
      attached.add(layer);
    }
  };
  renderer._prepareContentLayers = function () {
    prepare.call(this);
    attach();
  };
  attach();
  return () => {
    renderer._prepareContentLayers = prepare;
    attached.clear();
  };
}
