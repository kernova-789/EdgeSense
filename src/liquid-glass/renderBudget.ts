/** Only refracted backgrounds use this budget. Native text and charts keep
 * their own device-pixel resolution. A frosted background does not need a
 * full Retina framebuffer, especially on a continuously scrolling dashboard. */
export const GLASS_MAX_PIXEL_RATIO = 0.5;
export const GLASS_MAX_VIEWPORT_PIXELS = 524_288;
export const GLASS_MAX_CONTENT_PIXELS = 2_097_152;

export function resolveGlassPixelRatio(
  width: number,
  height: number,
  devicePixelRatio: number,
) {
  const area = Math.max(1, width) * Math.max(1, height);
  return Math.min(
    GLASS_MAX_PIXEL_RATIO,
    devicePixelRatio > 0 && Number.isFinite(devicePixelRatio)
      ? devicePixelRatio
      : 1,
    Math.sqrt(GLASS_MAX_VIEWPORT_PIXELS / area),
  );
}

export function glassPixelRatio() {
  // This runs at eleven hot call sites in LiquidGL, often more than once per
  // frame. clientWidth/clientHeight can flush pending layout after scrolling;
  // the window's layout viewport is enough for the fixed optical canvas.
  return resolveGlassPixelRatio(
    innerWidth,
    innerHeight,
    window.devicePixelRatio || 1,
  );
}

export function contentPixelRatio(width: number, height: number) {
  return Math.sqrt(
    GLASS_MAX_CONTENT_PIXELS / (Math.max(1, width) * Math.max(1, height)),
  );
}
