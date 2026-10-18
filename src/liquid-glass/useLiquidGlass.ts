import {
  nextTick,
  onBeforeUnmount,
  onMounted,
  readonly,
  ref,
  watch,
} from "vue";
import { glassAppearance, glassPreference } from "./preferences";
import { glassTintColor, glassTintOverlay } from "./appearance";
import { colorTheme, motionPreference } from "../appearance/preferences";
import { themeGlassOverlay, themeGlassTint } from "../appearance/themes";
import type {
  GlassRenderer,
  LiquidGLFactory,
  LiquidGLLens,
  LiquidGLRenderer,
} from "./types";

export interface LiquidGlassOptions {
  route?: () => unknown;
  theme?: () => string;
  palette?: () => unknown;
  /** Refresh content when initial API data has arrived. */
  ready?: () => boolean;
  content?: string;
  snapshot?: string;
  selector?: string;
  /** Must sit above page content and below the original live controls. */
  zIndex?: number;
}

interface Surface {
  source: HTMLElement;
  proxy: HTMLDivElement;
  ignoredBefore: string | null;
}

let instanceSequence = 0;
const activeRenderer = ref<GlassRenderer>("pending");
export const glassRenderer = readonly(activeRenderer);

/**
 * A single optical plane shared by all navigation surfaces. Empty lenses render
 * below the actual Vue controls; text, focus rings and touch targets stay native
 * DOM. A single cached content layer follows the scrolling main element every
 * frame; the fixed wallpaper is captured separately. The optical plane is
 * clipped to the lenses so cached text never replaces the native page.
 *
 * liquid-gl is pinned to 3.0.0. Its renderer's captureSnapshot and backend-ready
 * promise are isolated here because upstream has no public SPA refresh API yet.
 */
export function useLiquidGlass(options: LiquidGlassOptions = {}) {
  const status = ref<GlassRenderer>("pending");
  const selector = options.selector ?? "[data-liquid-glass]";
  const key = `edgesense-glass-${++instanceSequence}`;
  let mounted = false;
  let disposed = false;
  let generation = 0;
  let factory: LiquidGLFactory | undefined;
  let host: HTMLDivElement | undefined;
  let surfaces: Surface[] = [];
  let lenses: LiquidGLLens[] = [];
  let resizeObserver: ResizeObserver | undefined;
  let mutationObserver: MutationObserver | undefined;
  let motion: MediaQueryList;
  let transparency: MediaQueryList;
  let startupTimer = 0;
  let snapshotFrame = 0;
  let geometryFrame = 0;
  let motionSyncFrame = 0;
  let captureInFlight = false;
  let captureRequested = false;
  let refreshAfterStart = false;
  const globalCleanups: Array<() => void> = [];
  const rendererCleanups: Array<() => void> = [];

  function setStatus(value: GlassRenderer, reason = "") {
    status.value = value;
    activeRenderer.value = value;
    const root = document.documentElement;
    root.dataset.glassRenderer = value;
    root.dataset.glassReady = String(value !== "pending");
    if (reason) root.dataset.glassFallback = reason;
    else delete root.dataset.glassFallback;
  }

  function renderers() {
    return [
      ...new Set(
        lenses.flatMap((lens) => (lens.renderer ? [lens.renderer] : [])),
      ),
    ];
  }

  function getTheme() {
    return (
      options.theme?.() ?? document.documentElement.dataset.theme ?? "light"
    );
  }

  function tint(fallback = false) {
    const value = glassAppearance.value;
    const mode = getTheme() === "dark" ? "dark" : "light";
    return (
      (value.tint === "theme"
        ? themeGlassTint(colorTheme.value, mode, value.tintStrength, fallback)
        : undefined) ?? glassTintColor(value, mode === "dark", fallback)
    );
  }

  function tintOverlay() {
    const value = glassAppearance.value;
    const mode = getTheme() === "dark" ? "dark" : "light";
    return (
      (value.tint === "theme"
        ? themeGlassOverlay(colorTheme.value, mode, value.tintStrength)
        : undefined) ?? glassTintOverlay(value, mode === "dark")
    );
  }

  function opticalOptions() {
    const value = glassAppearance.value;
    return {
      refraction: value.refraction,
      aberration: value.aberration,
      bevelDepth: value.bevelDepth,
      bevelWidth: value.bevelWidth,
      frost: value.frost,
      specular: value.specular && motionPreference.value === "full",
      magnify: value.magnify,
      interaction:
        value.fluid && motionPreference.value === "full"
          ? ("fluid" as const)
          : ("none" as const),
      interactionStrength:
        value.interactionStrength *
        (matchMedia("(pointer: coarse)").matches ? 2 / 3 : 1),
      interactionRadius: value.interactionRadius,
      interactionViscosity: value.interactionViscosity,
    };
  }

  function applyAppearance() {
    if (!mounted || disposed) return;
    const value = glassAppearance.value;
    const dark = getTheme() === "dark";
    const style = document.documentElement.style;
    style.setProperty("--glass-blur", `${value.blur}px`);
    style.setProperty("--glass-mobile-blur", `${value.blur * 2}px`);
    style.setProperty("--glass-menu-blur", `${value.blur * 4}px`);
    style.setProperty(
      "--glass-fallback-blur",
      `${Math.min(48, value.blur * 8)}px`,
    );
    style.setProperty("--sidebar", tint(true));
    style.setProperty("--glass-tint-overlay", tintOverlay());
    style.setProperty(
      "--glass-rim",
      `rgba(${dark ? "209, 231, 255" : "255, 255, 255"}, ${Math.min(1, (dark ? 0.32 : 0.78) * value.highlight)})`,
    );
    style.setProperty(
      "--glass-glint",
      `rgba(${dark ? "222, 239, 255" : "255, 255, 255"}, ${Math.min(1, (dark ? 0.08 : 0.24) * value.highlight)})`,
    );
    style.setProperty(
      "--glass-inset-top",
      `rgba(${dark ? "222, 239, 255" : "255, 255, 255"}, ${Math.min(1, (dark ? 0.18 : 0.8) * value.highlight)})`,
    );
    style.setProperty(
      "--glass-inset-bottom",
      `rgba(${dark ? "161, 205, 235" : "255, 255, 255"}, ${Math.min(1, (dark ? 0.07 : 0.15) * value.highlight)})`,
    );
    const optics = opticalOptions();
    for (const lens of lenses) {
      Object.assign(lens.options, optics);
      lens.setTint(tint());
    }
    invalidateContent();
    for (const renderer of renderers()) renderer.render();
  }

  function rendererName(renderer: LiquidGLRenderer): GlassRenderer {
    const gl = renderer.backend?.gl;
    if (gl) {
      return String(gl.getParameter(gl.VERSION)).includes("WebGL 2")
        ? "webgl2"
        : "webgl";
    }
    return renderer.backend?.device ? "webgpu" : "css";
  }

  function clearRenderer() {
    window.clearTimeout(startupTimer);
    cancelAnimationFrame(snapshotFrame);
    cancelAnimationFrame(geometryFrame);
    cancelAnimationFrame(motionSyncFrame);
    startupTimer = snapshotFrame = geometryFrame = motionSyncFrame = 0;
    resizeObserver?.disconnect();
    resizeObserver = undefined;
    rendererCleanups.splice(0).forEach((cleanup) => cleanup());
    // destroy() releases library observers, RAFs, the shared GPU context,
    // worker, inline styles and canvases when its final lens is removed.
    lenses.splice(0).forEach((lens) => lens.destroy());
    for (const surface of surfaces) {
      delete surface.source.dataset.liquidActive;
      if (surface.ignoredBefore === null)
        surface.source.removeAttribute("data-liquid-ignore");
      else
        surface.source.setAttribute(
          "data-liquid-ignore",
          surface.ignoredBefore,
        );
    }
    surfaces = [];
    host?.remove();
    host = undefined;
    captureRequested = captureInFlight = refreshAfterStart = false;
  }

  function fallback(reason: string) {
    generation++;
    clearRenderer();
    setStatus("css", reason);
  }

  function syncGeometry() {
    geometryFrame = 0;
    const paths: string[] = [];
    for (const { source, proxy } of surfaces) {
      const bounds = source.getBoundingClientRect();
      const style = getComputedStyle(source);
      const visible =
        source.isConnected &&
        bounds.width > 0 &&
        bounds.height > 0 &&
        style.visibility !== "hidden" &&
        style.display !== "none";
      proxy.style.display = visible ? "block" : "none";
      if (!visible) continue;
      Object.assign(proxy.style, {
        left: `${bounds.left}px`,
        top: `${bounds.top}px`,
        width: `${bounds.width}px`,
        height: `${bounds.height}px`,
        borderRadius: style.borderRadius,
      });
      const { left: x, top: y, right, bottom, width, height } = bounds;
      const radius = Math.min(
        parseFloat(style.borderRadius) || 0,
        width / 2,
        height / 2,
      );
      paths.push(
        `M ${x + radius} ${y} H ${right - radius} A ${radius} ${radius} 0 0 1 ${right} ${y + radius}` +
          ` V ${bottom - radius} A ${radius} ${radius} 0 0 1 ${right - radius} ${bottom}` +
          ` H ${x + radius} A ${radius} ${radius} 0 0 1 ${x} ${bottom - radius}` +
          ` V ${y + radius} A ${radius} ${radius} 0 0 1 ${x + radius} ${y} Z`,
      );
    }
    // content draws into the same GPU canvas before refraction. Expose only
    // the lens interiors, preserving native DOM everywhere else.
    if (host)
      host.style.clipPath = paths.length
        ? `path("${paths.join(" ")}")`
        : "inset(100%)";
  }

  function queueGeometry() {
    if (!geometryFrame && host)
      geometryFrame = requestAnimationFrame(syncGeometry);
  }

  async function capture() {
    snapshotFrame = 0;
    if (!mounted || disposed || document.hidden || status.value === "css")
      return;
    if (status.value === "pending") {
      refreshAfterStart = true;
      return;
    }
    if (captureInFlight) {
      captureRequested = true;
      return;
    }
    captureInFlight = true;
    captureRequested = false;
    const version = generation;
    await nextTick();
    if (version !== generation || disposed) return;
    await Promise.allSettled(
      [
        ...document.querySelectorAll<HTMLImageElement>(".ambient-scene img"),
      ].map((image) => image.decode()),
    );
    if (version !== generation || disposed) return;
    syncGeometry();
    try {
      const results = await Promise.all(
        renderers().map((renderer) => renderer.captureSnapshot()),
      );
      if (version !== generation || disposed) return;
      if (results.some((result) => result === false)) {
        fallback("snapshot-unavailable");
        return;
      }
    } catch {
      if (version === generation && !disposed) fallback("snapshot-unavailable");
    } finally {
      if (version === generation) {
        captureInFlight = false;
        if (captureRequested) requestSnapshot();
      }
    }
  }

  function requestSnapshot() {
    if (!mounted || disposed || status.value === "css") return;
    if (status.value === "pending") {
      refreshAfterStart = true;
      return;
    }
    if (!snapshotFrame)
      snapshotFrame = requestAnimationFrame(() => void capture());
  }

  function invalidateContent() {
    for (const renderer of renderers())
      renderer._contentLayers.forEach((layer) => layer.invalidate());
  }

  function queueMotionSync() {
    if (motionSyncFrame || !host || disposed) return;
    motionSyncFrame = requestAnimationFrame(() => {
      motionSyncFrame = 0;
      // Upstream counts bubbling animation events. A node removed mid-motion
      // can lose its cancel event before it reaches main. At genuine idle,
      // discard that stale count instead of rasterising the page forever.
      for (const renderer of renderers()) {
        for (const layer of renderer._contentLayers) {
          if (
            layer.animations > 0 &&
            typeof layer.el.getAnimations === "function" &&
            !layer.el
              .getAnimations({ subtree: true })
              .some(
                (animation) =>
                  animation.playState === "running" || animation.pending,
              )
          ) {
            layer.animations = 0;
            layer.invalidate();
          }
        }
      }
    });
  }

  function markReady(lens: LiquidGLLens, version: number) {
    if (version !== generation || disposed || !lens.renderer) return;
    const surface = surfaces.find((item) => item.proxy === lens.el);
    if (surface) surface.source.dataset.liquidActive = "true";
    lens.renderer.canvas.dataset.liquidGlassRenderer = "";
    lens.renderer.canvas.setAttribute("aria-hidden", "true");
    const ready = surfaces.every(
      (item) => item.source.dataset.liquidActive === "true",
    );
    if (ready) {
      window.clearTimeout(startupTimer);
      setStatus(rendererName(lens.renderer));
      if (refreshAfterStart) {
        refreshAfterStart = false;
        requestSnapshot();
      }
    }
  }

  async function start() {
    if (!mounted || disposed) return;
    const version = ++generation;
    clearRenderer();
    document.documentElement.dataset.glassMotion = motion.matches
      ? "reduced"
      : "full";
    document.documentElement.dataset.glassTransparency = transparency.matches
      ? "reduced"
      : "full";
    document.documentElement.dataset.glassQuality = glassPreference.value;
    if (
      motion.matches ||
      transparency.matches ||
      glassPreference.value === "reduced" ||
      document.hidden
    ) {
      setStatus(
        "css",
        motion.matches
          ? "reduced-motion"
          : transparency.matches
            ? "reduced-transparency"
            : glassPreference.value === "reduced"
              ? "user-preference"
              : "hidden",
      );
      return;
    }
    setStatus("pending");
    try {
      factory ??= (await import("liquid-gl")).default as LiquidGLFactory;
      await nextTick();
      if (version !== generation || disposed) return;
      const targets = [...document.querySelectorAll<HTMLElement>(selector)];
      if (!targets.length) {
        setStatus("css", "no-surfaces");
        return;
      }
      host = document.createElement("div");
      host.dataset.liquidGlassLayer = key;
      host.setAttribute("data-liquid-ignore", "");
      host.setAttribute("aria-hidden", "true");
      host.style.cssText = `position:fixed;inset:0;pointer-events:none;z-index:${options.zIndex ?? 25};overflow:visible;`;
      surfaces = targets.map((source) => {
        const proxy = document.createElement("div");
        proxy.dataset.liquidLens = key;
        proxy.dataset.liquidKind = source.dataset.liquidKind ?? "navigation";
        proxy.style.cssText =
          "position:absolute;pointer-events:none;background:transparent;";
        host!.appendChild(proxy);
        const ignoredBefore = source.getAttribute("data-liquid-ignore");
        source.setAttribute("data-liquid-ignore", "");
        return { source, proxy, ignoredBefore };
      });
      // A single dye plane shares the lenses' rounded union clip. It also
      // covers the in-page preview, whose native DOM is masked by the content
      // layer. One plane avoids double tinting where two lenses overlap.
      const dye = document.createElement("div");
      dye.dataset.liquidGlassTint = "";
      dye.style.cssText = `position:absolute;inset:0;pointer-events:none;z-index:${(options.zIndex ?? 25) + 1};background:var(--glass-tint-overlay, transparent);`;
      host.appendChild(dye);
      document.body.appendChild(host);
      syncGeometry();
      const touch = matchMedia("(pointer: coarse)").matches;
      // The in-page preview belongs below the fixed chrome when it scrolls
      // underneath it. Keep all lenses in one renderer in that paint order.
      const orderedSurfaces = [...surfaces].sort(
        (a, b) =>
          Number(b.source.dataset.liquidKind === "preview") -
          Number(a.source.dataset.liquidKind === "preview"),
      );
      for (const [index, surface] of orderedSurfaces.entries()) {
        surface.proxy.id = `${key}-${index}`;
        const instances = factory({
          target: `#${surface.proxy.id}`,
          snapshot: options.snapshot ?? "body",
          engine: "auto",
          // 1x is enough for a refracted background; native DOM stays full DPI.
          resolution: Math.min(window.devicePixelRatio || 1, touch ? 1 : 1.25),
          zIndex: options.zIndex ?? 25,
          // Draw the cached main once, before all lenses. Its viewport position
          // is read by LiquidGL each frame, including during continuous scrolling.
          content:
            index === 0 ? (options.content ?? "#workspace-content") : false,
          ...opticalOptions(),
          shadow: false,
          reveal: "none",
          tilt: false,
          draggable: false,
          tint: tint(),
          on: { init: (lens) => markReady(lens, version) },
        });
        lenses.push(
          ...(!instances
            ? []
            : Array.isArray(instances)
              ? instances
              : [instances]),
        );
      }
      if (!lenses.length || lenses.every((lens) => !lens.renderer)) {
        fallback("gpu-unavailable");
        return;
      }
      resizeObserver = new ResizeObserver(queueGeometry);
      surfaces.forEach(({ source }) => resizeObserver!.observe(source));
      const activeRenderers = renderers();
      for (const renderer of activeRenderers) {
        renderer.canvas.dataset.liquidGlassRenderer = "";
        renderer.canvas.setAttribute("aria-hidden", "true");
        const onContextLost = () => {
          if (version === generation && !disposed) fallback("gpu-context-lost");
        };
        renderer.canvas.addEventListener("webglcontextlost", onContextLost);
        rendererCleanups.push(() =>
          renderer.canvas.removeEventListener(
            "webglcontextlost",
            onContextLost,
          ),
        );
      }
      startupTimer = window.setTimeout(() => {
        if (version === generation && status.value === "pending")
          fallback("initialisation-timeout");
      }, 8000);
      const backendReady = await Promise.all(
        activeRenderers.map((renderer) => renderer._backendReady),
      );
      if (version !== generation || disposed) return;
      if (backendReady.some((ready) => !ready)) {
        fallback("gpu-unavailable");
        return;
      }
      for (const renderer of activeRenderers) {
        void renderer.backend?.device?.lost.then(() => {
          if (version === generation && !disposed) fallback("gpu-device-lost");
        });
      }
    } catch {
      if (version === generation && !disposed)
        fallback("initialisation-unavailable");
    }
  }

  function refresh() {
    if (!mounted || disposed) return;
    const targets = [...document.querySelectorAll<HTMLElement>(selector)];
    if (
      targets.length !== surfaces.length ||
      targets.some((target, index) => target !== surfaces[index]?.source)
    ) {
      if (
        !motion.matches &&
        !transparency.matches &&
        glassPreference.value !== "reduced" &&
        !document.hidden
      )
        void start();
      return;
    }
    queueGeometry();
    invalidateContent();
  }

  if (options.route)
    watch(options.route, () => void nextTick(refresh), { flush: "post" });
  watch(glassPreference, () => void start(), { flush: "post" });
  watch(glassAppearance, applyAppearance, { deep: true, flush: "post" });
  watch(motionPreference, applyAppearance, { flush: "post" });
  if (options.ready)
    watch(options.ready, () => void nextTick(refresh), { flush: "post" });
  if (options.theme)
    watch(
      options.theme,
      () => {
        applyAppearance();
        requestSnapshot();
      },
      { flush: "post" },
    );
  if (options.palette)
    watch(
      options.palette,
      () => {
        applyAppearance();
        requestSnapshot();
      },
      { flush: "post" },
    );

  onMounted(() => {
    mounted = true;
    motion = matchMedia("(prefers-reduced-motion: reduce)");
    transparency = matchMedia("(prefers-reduced-transparency: reduce)");
    applyAppearance();
    const onPreference = () => void start();
    const onScroll = (event: Event) => {
      queueGeometry();
      // Main's parent scroll moves the cached texture without repainting it.
      // A nested scroller changes pixels inside main, so invalidate that cache.
      const content = document.querySelector(
        options.content ?? "#workspace-content",
      );
      if (event.target instanceof Node && content?.contains(event.target))
        invalidateContent();
    };
    const onInteraction = (event: Event) => {
      if (
        !(event.target instanceof Element) ||
        event.target.closest("[data-liquid-glass-layer]")
      )
        return;
      queueGeometry();
      // Native form properties (e.g. input.value) need not mutate attributes.
      if (
        document
          .querySelector(options.content ?? "#workspace-content")
          ?.contains(event.target)
      )
        invalidateContent();
    };
    const onVisibility = () => {
      if (document.hidden) fallback("hidden");
      else void start();
    };
    for (const query of [motion, transparency]) {
      query.addEventListener("change", onPreference);
      globalCleanups.push(() =>
        query.removeEventListener("change", onPreference),
      );
    }
    window.addEventListener("resize", queueGeometry, { passive: true });
    document.addEventListener("scroll", onScroll, {
      passive: true,
      capture: true,
    });
    document.addEventListener("click", onInteraction, { passive: true });
    document.addEventListener("change", onInteraction, { passive: true });
    document.addEventListener("input", onInteraction, { passive: true });
    document.addEventListener("visibilitychange", onVisibility);
    for (const name of [
      "animationend",
      "animationcancel",
      "transitionend",
      "transitioncancel",
    ])
      document.addEventListener(name, queueMotionSync, true);
    globalCleanups.push(
      () => window.removeEventListener("resize", queueGeometry),
      () => document.removeEventListener("scroll", onScroll, true),
      () => document.removeEventListener("click", onInteraction),
      () => document.removeEventListener("change", onInteraction),
      () => document.removeEventListener("input", onInteraction),
      () => document.removeEventListener("visibilitychange", onVisibility),
    );
    globalCleanups.push(() => {
      for (const name of [
        "animationend",
        "animationcancel",
        "transitionend",
        "transitioncancel",
      ])
        document.removeEventListener(name, queueMotionSync, true);
    });
    // Only structural additions/removals of glass targets trigger discovery.
    // Numeric data and chart mutations never request a full-page snapshot.
    mutationObserver = new MutationObserver((records) => {
      if (records.some((record) => record.removedNodes.length > 0))
        queueMotionSync();
      const changed = records.some((record) =>
        [...record.addedNodes, ...record.removedNodes].some(
          (node) =>
            node instanceof Element &&
            (node.matches(selector) || node.querySelector(selector)),
        ),
      );
      if (changed) refresh();
    });
    const app = document.querySelector("#app");
    if (app) mutationObserver.observe(app, { childList: true, subtree: true });
    void start();
  });

  onBeforeUnmount(() => {
    disposed = true;
    mounted = false;
    generation++;
    mutationObserver?.disconnect();
    globalCleanups.splice(0).forEach((cleanup) => cleanup());
    clearRenderer();
    setStatus("css", "unmounted");
  });

  return { renderer: readonly(status), refresh };
}
