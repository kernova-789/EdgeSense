import { onMounted, onUnmounted, watch, type Ref } from "vue";

export function backdropNeedsVeil(rgba: Uint8ClampedArray, dark: boolean) {
  let low = 255, high = 0;
  for (let i = 0; i < rgba.length; i += 4) {
    if (rgba[i + 3] < 100) continue;
    const light = .213 * rgba[i] + .715 * rgba[i + 1] + .072 * rgba[i + 2];
    low = Math.min(low, light);
    high = Math.max(high, light);
  }
  return high - low > 96 || (dark ? high > 136 : low < 120);
}

// Sample the wallpaper only when the user changes the artwork, viewport or
// appearance. During scrolling use content geometry, never canvas readback.
export function useBackdrop(workspace: Ref<HTMLElement | null>, revision: () => unknown) {
  let timer = 0;
  let resizeTimer = 0;
  let root: HTMLElement | null = null;
  let bar: HTMLElement | null = null;
  let scene: HTMLElement | null = null;
  let scroller: HTMLElement | null = null;

  function inspectWallpaper() {
    if (!scene || !root) return;
    const dark = document.documentElement.dataset.theme === "dark";
    const source = [...scene.querySelectorAll("img,canvas")].find(el =>
      el instanceof HTMLElement && el.offsetWidth > 0);
    if (!(source instanceof HTMLCanvasElement || source instanceof HTMLImageElement)) return;
    const w = source instanceof HTMLImageElement ? source.naturalWidth : source.width;
    const h = source instanceof HTMLImageElement ? source.naturalHeight : source.height;
    if (!w || !h) return;
    // Match the wallpaper's centered object-fit so a cropped bright strip
    // outside the viewport cannot change the material inside it.
    const fit = getComputedStyle(source).objectFit === "contain" ? Math.min : Math.max;
    const scale = fit(source.clientWidth / w, source.clientHeight / h);
    const tile = document.createElement("canvas");
    tile.width = 40;
    tile.height = 24;
    const ctx = tile.getContext("2d");
    if (!ctx) return;
    try {
      const width = tile.width * w * scale / source.clientWidth;
      const height = tile.height * h * scale / source.clientHeight;
      ctx.drawImage(source, (tile.width - width) / 2, (tile.height - height) / 2, width, height);
      root.toggleAttribute("data-busy-wallpaper", backdropNeedsVeil(ctx.getImageData(0, 0, 40, 3).data, dark));
      root.toggleAttribute("data-busy-sidebar", backdropNeedsVeil(ctx.getImageData(0, 0, 7, 24).data, dark));
    } catch {
      // Unreadable images get the conservative, higher contrast treatment.
      root.setAttribute("data-busy-wallpaper", "");
      root.setAttribute("data-busy-sidebar", "");
    }
  }

  function inspectOverlap() {
    timer = 0;
    if (!scroller || !bar) return;
    let level = "clear";
    if (scroller.scrollTop > 10) {
      const rect = bar.getBoundingClientRect();
      const y = rect.top + rect.height / 2;
      level = "content";
      for (const part of [.2, .5, .8]) {
        const below = document.elementsFromPoint(rect.left + rect.width * part, y);
        if (below.some(el => el.closest("#workspace-content :is(table, canvas, .signal-chart, .kpi-grid, .zone-card, .data-table)"))) {
          level = "dense";
          break;
        }
      }
    }
    if (bar.dataset.overlap !== level) bar.dataset.overlap = level;
  }

  function scroll() {
    if (scroller && scroller.scrollTop <= 10) {
      window.clearTimeout(timer);
      inspectOverlap();
    } else if (!timer) {
      timer = window.setTimeout(inspectOverlap, 75);
    }
  }

  function onTransitionEnd(event: TransitionEvent) {
    if (event.target === bar && event.propertyName === "height") scroll();
  }

  function resize() {
    window.clearTimeout(resizeTimer);
    resizeTimer = window.setTimeout(() => {
      inspectWallpaper();
      scroll();
    }, 140);
  }

  watch(revision, inspectWallpaper, { flush: "post" });
  onMounted(() => {
    scroller = workspace.value;
    bar = scroller?.querySelector(".topbar") ?? null;
    root = scroller?.closest(".app-shell") ?? null;
    scene = root?.querySelector(".ambient-scene") ?? null;
    scene?.addEventListener("load", inspectWallpaper, true);
    scroller?.addEventListener("scroll", scroll, { passive: true });
    bar?.addEventListener("transitionend", onTransitionEnd);
    window.addEventListener("resize", resize);
    inspectWallpaper();
    inspectOverlap();
  });
  onUnmounted(() => {
    window.clearTimeout(timer);
    window.clearTimeout(resizeTimer);
    window.removeEventListener("resize", resize);
    scene?.removeEventListener("load", inspectWallpaper, true);
    scroller?.removeEventListener("scroll", scroll);
    bar?.removeEventListener("transitionend", onTransitionEnd);
  });
}
