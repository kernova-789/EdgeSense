import {
  nextTick,
  onBeforeUnmount,
  onMounted,
  readonly,
  ref,
  watch,
} from "vue";
import { glassAppearance, glassPreference, useGlassViewport } from "./preferences";
import { attachEdgeFilter } from "./edgeRefraction";
import {
  deriveGlassSurfaceVars,
  effectiveTintStrength,
  glassClarityTier,
  glassTintColor,
  glassTintOverlay,
  resolveGlassOptics,
} from "./appearance";
import { colorTheme, motionPreference } from "../appearance/preferences";
import {
  effectiveOpaqueSurfaces,
  readabilityPreferences,
} from "../appearance/readability";
import {
  getColorTheme,
  themeGlassOverlay,
  themeGlassTint,
} from "../appearance/themes";
import { runningAnimations, synchronizeContentLayers } from "./liveContent";
import { glassPixelRatio } from "./renderBudget";
import { limitFluidPointerFrames } from "./interactionFrames";
import { coalesceChromeFrames } from "./chromeFrames";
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
  /** A completed background raster/fit change; never a slider's intermediate state. */
  background?: () => unknown;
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
  geometry?: {
    bounds: DOMRect;
    visible: boolean;
    radius: string;
    fixed: boolean;
  };
}

let instanceSequence = 0;
const activeRenderer = ref<GlassRenderer>("pending");
export const glassRenderer = readonly(activeRenderer);

/**
 * A single optical plane shared by all navigation surfaces. Empty lenses render
 * below the actual Vue controls; text, focus rings and touch targets stay native
 * DOM. The app keeps live content in the native browser compositor and samples
 * only the fixed wallpaper in the optical layer. Optional non-compositor hosts
 * retain the guarded content-layer path below.
 *
 * liquid-gl is pinned to 3.0.0. Its renderer's captureSnapshot and backend-ready
 * promise are isolated here because upstream has no public SPA refresh API yet.
 */
export function useLiquidGlass(options: LiquidGlassOptions = {}) {
  const status = ref<GlassRenderer>("pending");
  useGlassViewport();
  const selector = options.selector ?? "[data-liquid-glass]";
  const edges: NonNullable<ReturnType<typeof attachEdgeFilter>>[] = [];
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
  let chromeGeometryFrame = 0;
  let motionSyncFrame = 0;
  let contentPaintFrame = 0;
  let captureInFlight = false;
  let captureRequested = false;
  let refreshAfterStart = false;
  let compositorContent = false;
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
    const strength = effectiveTintStrength(value);
    return (
      (value.tint === "theme"
        ? themeGlassTint(colorTheme.value, mode, strength, fallback)
        : undefined) ?? glassTintColor(value, mode === "dark", fallback)
    );
  }

  function tintOverlay() {
    const value = glassAppearance.value;
    const mode = getTheme() === "dark" ? "dark" : "light";
    const strength = effectiveTintStrength(value);
    return (
      (value.tint === "theme"
        ? themeGlassOverlay(colorTheme.value, mode, strength)
        : undefined) ?? glassTintOverlay(value, mode === "dark")
    );
  }

  function opticalOptions() {
    const resolved = resolveGlassOptics(glassAppearance.value);
    const liveMonitoring = document
      .querySelector(options.content ?? "#workspace-content")
      ?.classList.contains("sensor-detail-page");
    return {
      refraction: resolved.refraction,
      aberration: resolved.aberration,
      bevelDepth: resolved.bevelDepth,
      bevelWidth: resolved.bevelWidth,
      frost: resolved.frost,
      // Live monitoring keeps decorative light/fluid static. A pointer moving
      // across 29 plots must not schedule a GPU wallpaper frame for each event.
      specular:
        resolved.specular && motionPreference.value === "full" && !liveMonitoring,
      magnify: resolved.magnify,
      interaction:
        resolved.fluid && motionPreference.value === "full" && !liveMonitoring
          ? ("fluid" as const)
          : ("none" as const),
      interactionStrength:
        resolved.interactionStrength *
        (matchMedia("(pointer: coarse)").matches ? 2 / 3 : 1),
      interactionRadius: resolved.interactionRadius,
      interactionViscosity: resolved.interactionViscosity,
    };
  }

  function applyAppearance() {
    if (!mounted || disposed) return;
    const value = glassAppearance.value;
    const mode = getTheme() === "dark" ? "dark" : "light";
    const dark = mode === "dark";
    const theme = getColorTheme(colorTheme.value);
    const root = document.documentElement;
    const style = root.style;

    root.dataset.glassClarity = glassClarityTier(value.transparency);
    delete root.dataset.glassPreset;
    const vars = deriveGlassSurfaceVars(
      value,
      dark,
      theme[mode].solid,
      theme.composition === "balanced",
    );
    for (const [cssVar, cssVal] of Object.entries(vars)) {
      style.setProperty(cssVar, cssVal);
    }
    style.setProperty("--sidebar", tint(true));
    style.setProperty("--glass-tint-overlay", tintOverlay());

    for (const edge of edges) edge.tune(value.transparency);
    if (!lenses.length) return;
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
    cancelAnimationFrame(chromeGeometryFrame);
    cancelAnimationFrame(motionSyncFrame);
    cancelAnimationFrame(contentPaintFrame);
    contentPaintFrame = 0;
    startupTimer = snapshotFrame = geometryFrame = chromeGeometryFrame = motionSyncFrame = 0;
    resizeObserver?.disconnect();
    resizeObserver = undefined;
    edges.splice(0).forEach(edge => edge.dispose());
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
    delete document.documentElement.dataset.glassContent;
    compositorContent = false;
  }

  function fallback(reason: string) {
    generation++;
    clearRenderer();
    setStatus("css", reason);
  }

  function syncGeometry(scroller?: Node) {
    if (geometryFrame) scroller = undefined;
    cancelAnimationFrame(geometryFrame);
    geometryFrame = 0;
    const paths: string[] = [];
    // Read all native geometry before changing proxy styles. Interleaving
    // reads and writes forces repeated layout during a single scroll event.
    const geometry = surfaces.map((surface) => {
      const { source, proxy } = surface;
      // Fixed chrome keeps its viewport rectangle even when nested inside
      // the workspace. Re-measure it on resize, preferences and route changes;
      // only a preview inside the scroller moves with this event.
      if (
        scroller &&
        surface.geometry &&
        (surface.geometry.fixed || !scroller.contains(source))
      )
        return { proxy, ...surface.geometry };
      const bounds = source.getBoundingClientRect();
      const style = getComputedStyle(source);
      const visible =
        source.isConnected &&
        bounds.width > 0 &&
        bounds.height > 0 &&
        bounds.left < innerWidth &&
        bounds.right > 0 &&
        bounds.top < innerHeight &&
        bounds.bottom > 0 &&
        style.visibility !== "hidden" &&
        style.display !== "none";
      surface.geometry = {
        bounds,
        visible,
        radius: style.borderRadius,
        fixed: style.position === "fixed",
      };
      return { proxy, ...surface.geometry };
    });
    for (const { proxy, bounds, visible, radius: borderRadius } of geometry) {
      const display = visible ? "block" : "none";
      if (proxy.style.display !== display) proxy.style.display = display;
      if (!visible) continue;
      const properties = {
        left: `${bounds.left}px`,
        top: `${bounds.top}px`,
        width: `${bounds.width}px`,
        height: `${bounds.height}px`,
        borderRadius,
      };
      for (const [property, value] of Object.entries(properties)) {
        const name = property as keyof typeof properties;
        if (proxy.style[name] !== value) proxy.style[name] = value;
      }
      const { left: x, top: y, right, bottom, width, height } = bounds;
      const radius = Math.min(
        parseFloat(borderRadius) || 0,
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
    const clip = paths.length ? `path("${paths.join(" ")}")` : "inset(100%)";
    if (host && host.style.clipPath !== clip) host.style.clipPath = clip;
  }

  function queueGeometry() {
    // The shared chrome frame prepares every lens together while resizing.
    // A second ResizeObserver RAF would measure and write the same boxes again.
    if (document.documentElement.dataset.sidebarMotion === "true" && lenses.length) return;
    if (!geometryFrame && host)
      geometryFrame = requestAnimationFrame(() => syncGeometry());
  }

  // Fixed chrome can move without a scroll/resize event. Follow only its finite
  // CSS transitions, then stop scheduling frames once native geometry settles.
  function syncAnimatedChrome() {
    chromeGeometryFrame = 0;
    if (!host || disposed || document.hidden ||
        document.documentElement.dataset.sidebarMotion === "true") return;
    const moving = surfaces.some(({ source }) =>
      source.matches(".sidebar, .topbar") &&
      source.getAnimations().some((animation) =>
        animation instanceof CSSTransition && animation.playState === "running" &&
        /^(width|height|transform|padding.*|border.*radius)$/.test(animation.transitionProperty),
      ),
    );
    syncGeometry();
    if (moving) chromeGeometryFrame = requestAnimationFrame(syncAnimatedChrome);
  }

  function onChromeTransition(event: Event) {
    if (document.documentElement.dataset.sidebarMotion === "true") return;
    if (!(event instanceof TransitionEvent) ||
        !(event.target instanceof HTMLElement) ||
        !event.target.matches(".sidebar, .topbar") ||
        !/^(width|height|transform|padding.*|border.*radius)$/.test(event.propertyName)) return;
    if (host && !chromeGeometryFrame)
      chromeGeometryFrame = requestAnimationFrame(syncAnimatedChrome);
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
    if (!mounted || disposed || status.value === "css" || status.value === "edge") return;
    if (status.value === "pending") {
      refreshAfterStart = true;
      return;
    }
    if (!snapshotFrame)
      snapshotFrame = requestAnimationFrame(() => void capture());
  }

  function invalidateContent(force = false) {
    for (const renderer of renderers())
      renderer._contentLayers.forEach((layer) => {
        if (force) layer.invalidate();
        else layer.dirty = true;
      });
  }

  function queueContentPaint() {
    if (contentPaintFrame || !host || disposed) return;
    contentPaintFrame = requestAnimationFrame(() => {
      contentPaintFrame = 0;
      invalidateContent();
      for (const renderer of renderers()) renderer.render();
    });
  }

  function queueMotionSync() {
    if (motionSyncFrame || !host || disposed || compositorContent) return;
    motionSyncFrame = requestAnimationFrame(() => {
      motionSyncFrame = 0;
      syncContentMotion();
    });
  }

  function syncContentMotion() {
    // Account for missed lifecycle events and ignored overlays. Only animate
    // the optical cache for targets that can actually contribute pixels to a
    // visible lens. The library bounds include refraction, magnification and
    // fluid displacement; they are deliberately wider than the lens itself.
    for (const renderer of renderers()) {
      const areas = renderer._videoSampleAreas?.filter(
        (area) =>
          area.left < innerWidth &&
          area.top < innerHeight &&
          area.left + area.width > 0 &&
          area.top + area.height > 0,
      );
      for (const layer of renderer._contentLayers) {
        const animations = runningAnimations(layer.el, areas);
        if (layer.animations !== animations) {
          layer.animations = animations;
          layer.dirty = true;
        }
      }
    }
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
    applyAppearance();
    if (
      motion.matches ||
      transparency.matches ||
      effectiveOpaqueSurfaces.value ||
      glassPreference.value === "reduced" ||
      document.hidden
    ) {
      setStatus(
        "css",
        effectiveOpaqueSurfaces.value
          ? "readability"
          : motion.matches
            ? "reduced-motion"
            : transparency.matches
              ? "reduced-transparency"
              : glassPreference.value === "reduced"
                ? "user-preference"
                : "hidden",
      );
      return;
    }
    if (glassPreference.value === "edge") {
      if (typeof SVGFEDisplacementMapElement === "undefined" ||
          !CSS.supports("backdrop-filter", "url(#edge-rim) blur(1px)")) {
        setStatus("css", "edge-unsupported");
        return;
      }
      for (const el of document.querySelectorAll<HTMLElement>(selector)) {
        const edge = attachEdgeFilter(el, glassAppearance.value.transparency, () => fallback("edge-unavailable"));
        if (!edge) return;
        edges.push(edge);
      }
      setStatus("edge");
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
      compositorContent = !!document
        .querySelector(options.content ?? "#workspace-content")
        ?.hasAttribute("data-liquid-compositor");
      document.documentElement.dataset.glassContent = compositorContent
        ? "compositor"
        : "optical";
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
          // Share the GPU pixel budget with the static wallpaper capture.
          // Native controls and charts retain their own full-DPI rendering.
          resolution: glassPixelRatio(),
          zIndex: options.zIndex ?? 25,
          // Draw the cached main once, before all lenses. Its viewport position
          // is read by LiquidGL each frame, including during continuous scrolling.
          content:
            index === 0 && !compositorContent
              ? (options.content ?? "#workspace-content")
              : false,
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
        rendererCleanups.push(synchronizeContentLayers(renderer));
        rendererCleanups.push(limitFluidPointerFrames(renderer));
        rendererCleanups.push(coalesceChromeFrames(renderer, () => {
          syncGeometry();
          for (const lens of lenses) lens.updateMetrics();
        }));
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
    if (glassPreference.value === "edge") {
      if (status.value === "edge" &&
          (targets.length !== edges.length || targets.some((el, i) => el !== edges[i].el))) void start();
      return;
    }
    if (
      targets.length !== surfaces.length ||
      targets.some((target, index) => target !== surfaces[index]?.source) ||
      compositorContent !==
        !!document
          .querySelector(options.content ?? "#workspace-content")
          ?.hasAttribute("data-liquid-compositor")
    ) {
      if (
        !motion.matches &&
        !transparency.matches &&
        !effectiveOpaqueSurfaces.value &&
        glassPreference.value !== "reduced" &&
        !document.hidden
      )
        void start();
      return;
    }
    queueGeometry();
    // The native-content policy is constant across routes. Monitoring pages
    // still suppress decorative continuous motion without rebuilding chrome.
    applyAppearance();
  }

  if (options.route)
    watch(options.route, () => void nextTick(refresh), { flush: "post" });
  watch(glassPreference, () => void start(), { flush: "post" });
  watch(effectiveOpaqueSurfaces, () => void start(), { flush: "post" });
  watch(readabilityPreferences, () => void nextTick(refresh), {
    deep: true,
    flush: "post",
  });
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
  if (options.background)
    watch(options.background, requestSnapshot, { flush: "post" });

  onMounted(() => {
    mounted = true;
    motion = matchMedia("(prefers-reduced-motion: reduce)");
    transparency = matchMedia("(prefers-reduced-transparency: reduce)");
    applyAppearance();
    const onPreference = () => void start();
    const onScroll = (event: Event) => {
      if (!host || status.value === "css") return;
      // Scroll events precede RAF callbacks. Move the preview proxy now so
      // LiquidGL's already-queued frame sees the current lens geometry.
      syncGeometry(event.target instanceof Node ? event.target : undefined);
      if (compositorContent) return;
      syncContentMotion();
      // Reconcile once more after LiquidGL refreshes a moving preview's
      // conservative sample bounds; fixed chrome is already current above.
      queueMotionSync();
      // The workspace only changes main's viewport position. LiquidGL moves
      // its cached texture each frame, without rasterising or uploading it.
      // A nested scroller changes pixels *inside* that cache and needs repaint.
      const content = document.querySelector(
        options.content ?? "#workspace-content",
      );
      if (event.target instanceof Node && content?.contains(event.target))
        queueContentPaint();
    };
    const onInteraction = (event: Event) => {
      if (!host || status.value === "css") return;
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
        invalidateContent(true);
    };
    const onVisibility = () => {
      if (document.hidden) fallback("hidden");
      else void start();
    };
    const onChartPaint = () => {
      if (host && status.value !== "css" && !compositorContent)
        queueContentPaint();
    };
    const onPaintState = (event: Event) => {
      if (
        !host ||
        compositorContent ||
        status.value === "css" ||
        !(event.target instanceof Element)
      )
        return;
      const content = document.querySelector(
        options.content ?? "#workspace-content",
      );
      if (!content?.contains(event.target)) return;
      if (event.target.closest("[data-liquid-ignore]")) return;
      // Scrolling moves plain text under the pointer too. Only controls and
      // cards with pointer-dependent styling need a hover/pressed repaint;
      // moving between children of the same control does not change that state.
      const control = event.type.startsWith("pointer")
        ? event.target.closest(
            "button, a, input, select, textarea, label, [tabindex], .machine-card, .sensor-hub-card",
          )
        : event.target;
      if (!control) return;
      if (
        event instanceof PointerEvent &&
        event.relatedTarget instanceof Node &&
        control.contains(event.relatedTarget)
      )
        return;
      queueContentPaint();
    };
    for (const query of [motion, transparency]) {
      query.addEventListener("change", onPreference);
      globalCleanups.push(() =>
        query.removeEventListener("change", onPreference),
      );
    }
    window.addEventListener("resize", queueGeometry, { passive: true });
    for (const name of ["transitionrun", "transitionend", "transitioncancel"]) {
      document.addEventListener(name, onChromeTransition, true);
      globalCleanups.push(() => document.removeEventListener(name, onChromeTransition, true));
    }
    document.addEventListener("scroll", onScroll, {
      passive: true,
      capture: true,
    });
    document.addEventListener("click", onInteraction, { passive: true });
    document.addEventListener("change", onInteraction, { passive: true });
    document.addEventListener("input", onInteraction, { passive: true });
    document.addEventListener("visibilitychange", onVisibility);
    document.addEventListener("edgesense:chart-painted", onChartPaint);
    for (const name of [
      "focusin",
      "focusout",
      "pointerover",
      "pointerout",
      "pointerdown",
      "pointerup",
      "pointercancel",
    ])
      document.addEventListener(name, onPaintState, true);
    for (const name of [
      "animationstart",
      "transitionrun",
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
      () =>
        document.removeEventListener("edgesense:chart-painted", onChartPaint),
      () => {
        for (const name of [
          "focusin",
          "focusout",
          "pointerover",
          "pointerout",
          "pointerdown",
          "pointerup",
          "pointercancel",
        ])
          document.removeEventListener(name, onPaintState, true);
      },
    );
    globalCleanups.push(() => {
      for (const name of [
        "animationstart",
        "transitionrun",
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
