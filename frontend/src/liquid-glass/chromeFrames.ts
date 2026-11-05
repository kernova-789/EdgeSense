import type { LiquidGLRenderer } from "./types";

/** v3 renders synchronously from each lens ResizeObserver as well as its ticker.
 * During a chrome resize, refresh both lenses first and submit one shared frame. */
export function coalesceChromeFrames(
  renderer: LiquidGLRenderer,
  prepare: () => void,
) {
  const render = renderer.render;
  let frame = 0;
  const scheduled = function (this: LiquidGLRenderer) {
    if (document.documentElement.dataset.sidebarMotion !== "true") {
      cancelAnimationFrame(frame);
      frame = 0;
      render.call(this);
      return;
    }
    if (frame) return;
    frame = requestAnimationFrame(() => {
      frame = 0;
      prepare();
      render.call(renderer);
    });
  };
  renderer.render = scheduled;
  return () => {
    cancelAnimationFrame(frame);
    frame = 0;
    if (renderer.render === scheduled) renderer.render = render;
  };
}
