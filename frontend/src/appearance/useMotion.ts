import { nextTick, onBeforeUnmount, onMounted, watch } from "vue";
import { motionPreference } from "./preferences";

interface MotionOptions {
  route: () => string;
  ready: () => boolean;
  section?: () => string;
}

type MotionKind =
  | "panel"
  | "content"
  | "reveal"
  | "surface"
  | "selection"
  | "press"
  | "toast"
  | "dialog"
  | "pill";

interface RunningMotion {
  kind: MotionKind;
  clear: () => void;
}

const durations: Record<MotionKind, number> = {
  panel: 260,
  content: 220,
  reveal: 260,
  surface: 360,
  selection: 240,
  press: 180,
  toast: 300,
  dialog: 300,
  pill: 220,
};

/**
 * Finite CSS animations let LiquidGL observe their normal animation lifecycle.
 * Only individual surfaces move: the scrolling workspace and its main content
 * never acquire an animated transform, opacity, or permanent stacking context.
 */
export function useMotion(options: MotionOptions) {
  const running = new Map<HTMLElement, RunningMotion>();
  let mounted = false;
  let query: MediaQueryList | undefined;
  let bodyObserver: MutationObserver | undefined;
  let preferenceObserver: MutationObserver | undefined;
  let pageFrame = 0;
  let pageVersion = 0;
  let pageScheduled = false;
  let selectionFrame = 0;
  let selectionVersion = 0;
  let revealObserver: IntersectionObserver | undefined;
  const pendingReveals = new Set<HTMLElement>();
  const seenReveals = new WeakSet<HTMLElement>();

  function reduced() {
    return (
      !mounted ||
      document.hidden ||
      document.documentElement.dataset.sidebarMotion === "true" ||
      motionPreference.value === "reduced" ||
      query?.matches
    );
  }

  function visible(element: HTMLElement) {
    const rect = element.getBoundingClientRect();
    return (
      rect.width > 0 &&
      rect.height > 0 &&
      rect.bottom > 0 &&
      rect.top < window.innerHeight &&
      rect.right > 0 &&
      rect.left < window.innerWidth
    );
  }

  function animate(element: HTMLElement, kind: MotionKind, delay = 0) {
    if (reduced() || !visible(element) || running.has(element)) return;
    if (
      ["surface", "panel", "dialog", "reveal"].includes(kind) &&
      document.activeElement?.matches("input, select, textarea") &&
      element.contains(document.activeElement)
    )
      return;
    const className = `edge-motion-${kind}`;
    const animationName =
      kind === "press" ? "edge-press-settle" : `edge-${kind}-in`;
    const priorDelay = element.style.getPropertyValue("--edge-motion-delay");
    const priorPriority = element.style.getPropertyPriority(
      "--edge-motion-delay",
    );
    const priorTransform = element.style.getPropertyValue(
      "--edge-motion-base-transform",
    );
    const priorTransformPriority = element.style.getPropertyPriority(
      "--edge-motion-base-transform",
    );
    const priorOpacity = element.style.getPropertyValue(
      "--edge-motion-base-opacity",
    );
    const priorOpacityPriority = element.style.getPropertyPriority(
      "--edge-motion-base-opacity",
    );
    const appearance = getComputedStyle(element);
    const baseTransform = appearance.transform;
    const baseOpacity = appearance.opacity;
    let timer = 0;
    const clear = () => {
      if (!running.has(element)) return;
      running.delete(element);
      window.clearTimeout(timer);
      element.removeEventListener("animationstart", start);
      element.removeEventListener("animationend", finish);
      element.removeEventListener("animationcancel", finish);
      element.classList.remove(className);
      if (priorDelay)
        element.style.setProperty(
          "--edge-motion-delay",
          priorDelay,
          priorPriority,
        );
      else element.style.removeProperty("--edge-motion-delay");
      if (priorTransform)
        element.style.setProperty(
          "--edge-motion-base-transform",
          priorTransform,
          priorTransformPriority,
        );
      else element.style.removeProperty("--edge-motion-base-transform");
      if (priorOpacity)
        element.style.setProperty(
          "--edge-motion-base-opacity",
          priorOpacity,
          priorOpacityPriority,
        );
      else element.style.removeProperty("--edge-motion-base-opacity");
    };
    const matches = (event: AnimationEvent) =>
      event.target === element &&
      event.animationName === animationName &&
      !event.pseudoElement;
    const start = (event: AnimationEvent) => {
      if (!matches(event)) return;
      window.clearTimeout(timer);
      timer = window.setTimeout(clear, durations[kind] + 100);
    };
    const finish = (event: AnimationEvent) => {
      // Nested content and a dialog's ::backdrop have separate lifetimes.
      if (matches(event)) clear();
    };
    running.set(element, { kind, clear });
    element.addEventListener("animationstart", start);
    element.addEventListener("animationend", finish);
    element.addEventListener("animationcancel", finish);
    element.style.setProperty("--edge-motion-delay", `${delay}ms`);
    element.style.setProperty(
      "--edge-motion-base-transform",
      baseTransform === "none" ? "translate(0, 0)" : baseTransform,
    );
    element.style.setProperty("--edge-motion-base-opacity", baseOpacity);
    element.classList.add(className);
    // Give a busy renderer time to dispatch the first animation frame. Once
    // started, its normal duration/end event controls cleanup instead.
    timer = window.setTimeout(clear, 1500 + delay);
  }

  function cancel(kind?: MotionKind) {
    for (const motion of [...running.values()]) {
      if (!kind || motion.kind === kind) motion.clear();
    }
  }

  function revealLocal(
    element: HTMLElement,
    kind: "reveal" | "content" = "reveal",
    delay = 0,
  ) {
    if (!element.isConnected || reduced() || pageScheduled) return;
    // A local cue must not compound an enclosing page/dialog entrance or turn
    // a long form / multi-canvas panel into a large animated texture.
    for (
      let parent = element.parentElement;
      parent;
      parent = parent.parentElement
    )
      if (running.has(parent)) return;
    const box = element.getBoundingClientRect();
    if (
      box.height > Math.min(320, innerHeight * 0.65) ||
      box.width * box.height > innerWidth * innerHeight * 0.45
    )
      return;
    animate(element, kind, delay);
  }

  function registerReveal(element: HTMLElement) {
    if (seenReveals.has(element) || !element.isConnected) return;
    seenReveals.add(element);
    if (!revealObserver) {
      revealLocal(element);
      return;
    }
    pendingReveals.add(element);
    revealObserver.observe(element);
  }

  function releaseRemoved(root: HTMLElement) {
    for (const element of pendingReveals)
      if (root === element || root.contains(element)) {
        revealObserver?.unobserve(element);
        pendingReveals.delete(element);
        seenReveals.delete(element);
      }
    for (const [element, motion] of running)
      if (root === element || root.contains(element)) motion.clear();
  }

  function stopPendingPage() {
    pageVersion++;
    cancelAnimationFrame(pageFrame);
    pageFrame = 0;
    pageScheduled = false;
    selectionVersion++;
    cancelAnimationFrame(selectionFrame);
    selectionFrame = 0;
  }

  function topLevelSurfaces(root: ParentNode) {
    return [
      ...root.querySelectorAll<HTMLElement>(".glass, .overview-summary"),
    ].filter(
      (element) =>
        !element.parentElement?.closest(".glass, .overview-summary") &&
        !element.closest("dialog") &&
        !element.closest("[data-motion-local]") &&
        visible(element),
    );
  }

  async function enterPage() {
    stopPendingPage();
    cancel("surface");
    cancel("content");
    cancel("reveal");
    if (reduced() || !options.ready()) return;
    pageScheduled = true;
    const version = pageVersion;
    await nextTick();
    if (!mounted || version !== pageVersion) return;
    pageFrame = requestAnimationFrame(() => {
      pageFrame = 0;
      pageScheduled = false;
      if (version !== pageVersion || reduced()) return;
      const main = document.getElementById("workspace-content");
      if (!main) return;
      const heading = main.querySelector<HTMLElement>(".page-heading");
      if (heading) animate(heading, "surface");
      // Offscreen content keeps its native appearance and never waits for an
      // intersection observer before becoming usable.
      topLevelSurfaces(main)
        .slice(0, 10)
        .forEach((element, index) =>
          animate(element, "surface", Math.min(126, 28 + index * 22)),
        );
    });
  }

  function statusTone(value: string | null) {
    return value?.match(/\b(normal|warning|unknown|blue)\b/)?.[0] ?? "";
  }

  function observeChanges(records: MutationRecord[]) {
    const newElements = new Set<HTMLElement>();
    let localCount = 0;
    for (const record of records) {
      if (
        record.type === "attributes" &&
        record.target instanceof HTMLElement
      ) {
        const element = record.target;
        if (
          record.attributeName === "open" &&
          element.matches("dialog.modal[open]")
        )
          animate(element, "dialog");
        if (
          record.attributeName === "open" &&
          element.matches("details[open][data-motion-details]")
        ) {
          const selector = element.dataset.motionDetails!;
          let count = 0;
          for (const child of element.querySelectorAll<HTMLElement>(selector)) {
            if (!visible(child)) continue;
            revealLocal(child, "reveal", count * 24);
            if (++count === 3) break;
          }
        }
        if (
          record.attributeName === "data-motion-key" &&
          record.oldValue !== element.dataset.motionKey &&
          localCount++ < 6
        )
          revealLocal(element, "content");
        if (
          record.attributeName === "class" &&
          element.matches(".status-pill") &&
          statusTone(record.oldValue) !== statusTone(element.className)
        )
          animate(element, "pill");
      }
      for (const node of record.removedNodes)
        if (node instanceof HTMLElement) releaseRemoved(node);
      for (const node of record.addedNodes) {
        if (!(node instanceof HTMLElement)) continue;
        newElements.add(node);
        node
          .querySelectorAll<HTMLElement>(
            ".toast, dialog.modal[open], .status-pill, .glass, .overview-summary, .notice, [data-motion-enter], [data-motion-reveal]",
          )
          .forEach((element) => newElements.add(element));
      }
    }
    let surfaceIndex = 0;
    for (const element of newElements) {
      if (element.matches("[data-motion-reveal]")) registerReveal(element);
      if (element.matches(".toast")) animate(element, "toast");
      else if (element.matches("dialog.modal[open]"))
        animate(element, "dialog");
      else if (element.matches(".status-pill")) animate(element, "pill");
      else if (
        !pageScheduled &&
        options.ready() &&
        element.matches(".glass, .overview-summary") &&
        !element.closest("[data-motion-local]") &&
        !element.closest("#sensor-detail-panel") &&
        element.closest("#workspace-content") &&
        !element.parentElement?.closest(".glass, .overview-summary")
      )
        animate(element, "surface", Math.min(100, surfaceIndex++ * 22));
      else if (
        element.matches(".notice, [data-motion-enter]") &&
        localCount++ < 6
      )
        revealLocal(element);
    }
  }

  async function revealSelection(root: HTMLElement) {
    const selector = root.dataset.selectionReveal;
    if (!selector) return;
    const version = ++selectionVersion;
    cancelAnimationFrame(selectionFrame);
    cancel("content");
    await nextTick();
    if (version !== selectionVersion || !root.isConnected || reduced()) return;
    selectionFrame = requestAnimationFrame(() => {
      selectionFrame = 0;
      if (version !== selectionVersion || !root.isConnected || reduced())
        return;
      let count = 0;
      for (const element of document.querySelectorAll<HTMLElement>(selector)) {
        if (!visible(element)) continue;
        const box = element.getBoundingClientRect();
        // Fade two small content regions, never a long results list or a
        // multi-canvas telemetry panel. The new data is already interactive.
        if (
          box.height > Math.min(360, innerHeight * 0.65) ||
          box.width * box.height > innerWidth * innerHeight * 0.5
        )
          continue;
        animate(element, "content");
        if (++count === 2) break;
      }
    });
  }

  function onSelectionChange(event: Event) {
    if (event.target instanceof HTMLElement && !reduced())
      void revealSelection(event.target);
  }

  function onControlFocus(event: FocusEvent) {
    if (
      !(event.target instanceof Element) ||
      !event.target.matches("input, select, textarea")
    )
      return;
    // Finish decorative entrance before positioning a popup or editing a
    // field. Delayed page motion must not move a control under the user's hand.
    for (const [element, motion] of running)
      if (
        ["surface", "panel", "dialog", "reveal"].includes(motion.kind) &&
        element.contains(event.target)
      )
        motion.clear();
  }

  function onControlChange(event: Event) {
    // Range input can fire on every pointer pixel. Feedback runs only on the
    // committed change, and only on its small numeric readout.
    if (
      !(event.target instanceof HTMLInputElement) ||
      event.target.type !== "range"
    )
      return;
    const output = event.target
      .closest(
        ".glass-slider-control, .reading-size-control, .background-range",
      )
      ?.querySelector<HTMLElement>("output");
    if (output) revealLocal(output, "content");
  }

  // One touch sample, no pointer tracking over the live signal canvases.
  let lit: HTMLElement | undefined;
  let lightTimer = 0;
  function clearLight() {
    window.clearTimeout(lightTimer);
    if (!lit) return;
    delete lit.dataset.touchLight;
    lit.style.removeProperty("--touch-x");
    lit.style.removeProperty("--touch-y");
    lit = undefined;
  }
  function light(event: PointerEvent) {
    clearLight();
    if (reduced() || event.button !== 0 || !event.isPrimary || !(event.target instanceof Element)) return;
    const el = event.target.closest<HTMLElement>(
      ".nav-link, .panel-navigation a, .tab-btn, .btn, .top-actions button, .equipment footer :is(a,button), .fleet-summary button",
    );
    if (!el || el.matches(":disabled, [aria-disabled=true]")) return;
    const rect = el.getBoundingClientRect();
    el.style.setProperty("--touch-x", (event.clientX - rect.left) + "px");
    el.style.setProperty("--touch-y", (event.clientY - rect.top) + "px");
    el.dataset.touchLight = "";
    lit = el;
    lightTimer = window.setTimeout(clearLight, 310);
  }

  function onClick(event: MouseEvent) {
    if (reduced() || !(event.target instanceof Element)) return;
    const control = event.target.closest<HTMLElement>(
      "button, a.button, .nav-link, [role='tab']",
    );
    if (
      !control ||
      control.matches(":disabled, [aria-disabled='true']") ||
      !control.isConnected
    )
      return;
    // The fixed glass surfaces retain their geometry; their native icons can
    // still offer feedback without moving the GPU lens itself.
    const chromeIcon = control.closest(".sidebar, .topbar")
      ? control.querySelector<HTMLElement>("svg")
      : null;
    if (control.closest("[data-selection-rail]")) return;
    // These controls already respond to pointerdown in CSS.
    if (chromeIcon || control.matches(".btn,.fleet-summary button,.equipment footer button")) return;
    const selection = control.closest(
      ".segmented, .settings-tabs, .theme-options, .color-theme-card, .appearance-modes, .appearance-motion-options, .material-options, .glass-presets, [role='tablist']",
    );
    animate(control, selection ? "selection" : "press");
  }

  function onPreferenceChange() {
    const mode =
      motionPreference.value === "reduced" || query?.matches
        ? "reduced"
        : "full";
    if (document.documentElement.dataset.motion !== mode)
      document.documentElement.dataset.motion = mode;
    if (reduced()) {
      stopPendingPage();
      cancel();
    }
  }

  function onVisibility() {
    if (document.hidden) {
      document.documentElement.dataset.motionPaused = "true";
      stopPendingPage();
      cancel();
    } else delete document.documentElement.dataset.motionPaused;
  }

  watch([options.route, options.ready], () => void enterPage(), {
    flush: "post",
  });
  if (options.section)
    watch(
      options.section,
      async () => {
        cancel("panel");
        await nextTick();
        const panel = document.getElementById("sensor-detail-panel");
        if (!panel) return;
        // A feature panel can contain 29 canvases and be thousands of pixels
        // tall. Animate two small visible surfaces, never that entire layer.
        const targets: HTMLElement[] = [];
        for (const element of panel.querySelectorAll<HTMLElement>(
          ".section-heading, .signal-panel, .feature-trend-card, .config-section",
        )) {
          if (
            targets.some((parent) => parent.contains(element)) ||
            !visible(element)
          )
            continue;
          const box = element.getBoundingClientRect();
          if (
            box.height > window.innerHeight ||
            box.width * box.height > window.innerWidth * window.innerHeight
          )
            continue;
          targets.push(element);
          if (targets.length === 2) break;
        }
        targets.forEach((element, index) =>
          animate(element, "panel", index * 30),
        );
      },
      { flush: "post" },
    );
  watch(motionPreference, onPreferenceChange, { flush: "post" });

  onMounted(() => {
    mounted = true;
    query = matchMedia("(prefers-reduced-motion: reduce)");
    query.addEventListener("change", onPreferenceChange);
    onPreferenceChange();
    if (typeof IntersectionObserver !== "undefined")
      revealObserver = new IntersectionObserver(
        (entries) => {
          let count = 0;
          for (const entry of entries) {
            if (!entry.isIntersecting) continue;
            const element = entry.target as HTMLElement;
            revealObserver?.unobserve(element);
            pendingReveals.delete(element);
            // A first visible heading can arrive with its enclosing page card;
            // six short cues per batch is enough even in dense settings pages.
            if (count < 6) revealLocal(element, "reveal", count++ * 24);
          }
        },
        { threshold: 0.15 },
      );
    document
      .querySelectorAll<HTMLElement>("[data-motion-reveal]")
      .forEach(registerReveal);
    bodyObserver = new MutationObserver(observeChanges);
    bodyObserver.observe(document.body, {
      subtree: true,
      childList: true,
      attributes: true,
      attributeFilter: ["open", "class", "data-motion-key"],
      attributeOldValue: true,
    });
    preferenceObserver = new MutationObserver(onPreferenceChange);
    preferenceObserver.observe(document.documentElement, {
      attributes: true,
      attributeFilter: ["data-motion", "data-sidebar-motion"],
    });
    document.addEventListener("pointerdown", light, { capture: true, passive: true });
    document.addEventListener("pointercancel", clearLight, true);
    document.addEventListener("click", onClick, { passive: true });
    document.addEventListener("focusin", onControlFocus);
    document.addEventListener("change", onControlChange);
    document.addEventListener("edgesense:selection-change", onSelectionChange);
    document.addEventListener("visibilitychange", onVisibility);
    onVisibility();
    void enterPage();
  });

  onBeforeUnmount(() => {
    mounted = false;
    stopPendingPage();
    bodyObserver?.disconnect();
    revealObserver?.disconnect();
    pendingReveals.clear();
    preferenceObserver?.disconnect();
    cancel();
    query?.removeEventListener("change", onPreferenceChange);
    clearLight();
    document.removeEventListener("pointerdown", light, true);
    document.removeEventListener("pointercancel", clearLight, true);
    document.removeEventListener("click", onClick);
    document.removeEventListener("focusin", onControlFocus);
    document.removeEventListener("change", onControlChange);
    document.removeEventListener(
      "edgesense:selection-change",
      onSelectionChange,
    );
    document.removeEventListener("visibilitychange", onVisibility);
    delete document.documentElement.dataset.motionPaused;
  });
}
