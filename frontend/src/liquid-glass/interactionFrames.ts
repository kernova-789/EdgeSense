import type { LiquidGLRenderer } from "./types";

/** v3 keeps its global pointer after interaction is disabled on an SPA route.
 * Ignore it for frame scheduling outside fluid lenses; keep upstream settling,
 * snapshots, real content changes and specular rendering fully operational. */
export function limitFluidPointerFrames(renderer: LiquidGLRenderer) {
  const needsFrame = renderer._needsFrame;
  if (!needsFrame || !renderer.lenses) return () => {};
  const limited = function (this: LiquidGLRenderer, lower: LiquidGLRenderer[]) {
    const pointer = this._fluidPointer;
    if (
      !pointer ||
      (pointer.active &&
        this.lenses?.some((lens) => {
          const box = lens.rectPx;
          return (
            lens.options.interaction === "fluid" &&
            box &&
            box.width > 0 &&
            box.height > 0 &&
            pointer.x >= box.left &&
            pointer.x <= box.left + box.width &&
            pointer.y >= box.top &&
            pointer.y <= box.top + box.height
          );
        }))
    )
      return needsFrame.call(this, lower);
    this._fluidPointer = null;
    try {
      return needsFrame.call(this, lower);
    } finally {
      this._fluidPointer = pointer;
    }
  };
  renderer._needsFrame = limited;
  return () => {
    if (renderer._needsFrame === limited) renderer._needsFrame = needsFrame;
  };
}
