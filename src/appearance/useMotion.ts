import { nextTick, onBeforeUnmount, onMounted, watch } from "vue";
import { motionPreference } from "./preferences";

interface MotionOptions {
  route: () => string;
  ready: () => boolean;
}

type MotionKind =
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

  function reduced() {
    return (
      !mounted ||
      document.hidden ||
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

  function stopPendingPage() {
    pageVersion++;
    cancelAnimationFrame(pageFrame);
    pageFrame = 0;
    pageScheduled = false;
  }

  function topLevelSurfaces(root: ParentNode) {
    return [
      ...root.querySelectorAll<HTMLElement>(".glass, .overview-summary"),
    ].filter(
      (element) =>
        !element.parentElement?.closest(".glass, .overview-summary") &&
        !element.closest("dialog") &&
        visible(element),
    );
  }

  async function enterPage() {
    stopPendingPage();
    cancel("surface");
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
    if (reduced()) return;
    const newElements = new Set<HTMLElement>();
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
          record.attributeName === "class" &&
          element.matches(".status-pill") &&
          statusTone(record.oldValue) !== statusTone(element.className)
        )
          animate(element, "pill");
      }
      for (const node of record.addedNodes) {
        if (!(node instanceof HTMLElement)) continue;
        newElements.add(node);
        node
          .querySelectorAll<HTMLElement>(
            ".toast, dialog.modal[open], .status-pill, .glass, .overview-summary",
          )
          .forEach((element) => newElements.add(element));
      }
    }
    let surfaceIndex = 0;
    for (const element of newElements) {
      if (element.matches(".toast")) animate(element, "toast");
      else if (element.matches("dialog.modal[open]"))
        animate(element, "dialog");
      else if (element.matches(".status-pill")) animate(element, "pill");
      else if (
        !pageScheduled &&
        options.ready() &&
        element.matches(".glass, .overview-summary") &&
        element.closest("#workspace-content") &&
        !element.parentElement?.closest(".glass, .overview-summary")
      )
        animate(element, "surface", Math.min(100, surfaceIndex++ * 22));
    }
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
    if (chromeIcon) return; // CSS handles icon feedback in the fixed chrome.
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
  watch(motionPreference, onPreferenceChange, { flush: "post" });

  onMounted(() => {
    mounted = true;
    query = matchMedia("(prefers-reduced-motion: reduce)");
    query.addEventListener("change", onPreferenceChange);
    onPreferenceChange();
    bodyObserver = new MutationObserver(observeChanges);
    bodyObserver.observe(document.body, {
      subtree: true,
      childList: true,
      attributes: true,
      attributeFilter: ["open", "class"],
      attributeOldValue: true,
    });
    preferenceObserver = new MutationObserver(onPreferenceChange);
    preferenceObserver.observe(document.documentElement, {
      attributes: true,
      attributeFilter: ["data-motion"],
    });
    document.addEventListener("click", onClick, { passive: true });
    document.addEventListener("visibilitychange", onVisibility);
    onVisibility();
    void enterPage();
  });

  onBeforeUnmount(() => {
    mounted = false;
    stopPendingPage();
    bodyObserver?.disconnect();
    preferenceObserver?.disconnect();
    cancel();
    query?.removeEventListener("change", onPreferenceChange);
    document.removeEventListener("click", onClick);
    document.removeEventListener("visibilitychange", onVisibility);
    delete document.documentElement.dataset.motionPaused;
  });
}
