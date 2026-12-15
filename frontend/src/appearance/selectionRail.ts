import type { ObjectDirective } from "vue";
import { motionPreference } from "./preferences";

// Read the current presentation once on selection changes. Reversals start
// at the visible lens, even if its previous movement hasn't finished yet.
function moveLens(el: HTMLElement, from: DOMRect, to: DOMRect) {
  if (!from.width || !to.width || !el.animate) return;
  const dx = from.x + from.width / 2 - to.x - to.width / 2;
  const dy = from.y + from.height / 2 - to.y - to.height / 2;
  if (Math.hypot(dx, dy) < 1) return;
  const vertical = Math.abs(dy) > Math.abs(dx);
  const stretch = vertical ? "scale(.96, 1.11)" : "scale(1.11, .96)";
  const bounce = vertical ? "scale(1.01, .98)" : "scale(.98, 1.01)";
  const over = (distance: number) => -Math.sign(distance) * Math.min(3, Math.abs(distance) * .04);
  const slide = el.animate([
    { transform: `translate(${dx}px,${dy}px) scale(${from.width / to.width},${from.height / to.height})` },
    { transform: `translate(${dx * .48}px,${dy * .48}px) ${stretch}`, offset: .34 },
    { transform: `translate(${over(dx)}px,${over(dy)}px) ${bounce}`, offset: .8 },
    { transform: "none" },
  ], { duration: 320, easing: "cubic-bezier(.22,.68,.3,1)" });
  // Anchor to this measurement frame. With a busy compositor the default
  // start can otherwise wait several frames behind the route change.
  if (document.timeline.currentTime != null) slide.startTime = document.timeline.currentTime;
  return slide;
}

interface RailOptions {
  value: string;
  selector: string;
}
interface RailState {
  value: string;
  selector: string;
  queue: () => void;
  destroy: () => void;
}
const states = new WeakMap<HTMLElement, RailState>();
/** A native moving selection, never an animated LiquidGL lens or backdrop. */
export const vSelectionRail: ObjectDirective<HTMLElement, RailOptions> = {
  mounted(root, { value }) {
    const rail = document.createElement("span");
    rail.className = "selection-rail";
    rail.setAttribute("aria-hidden", "true");
    rail.setAttribute("data-liquid-ignore", "");
    // The host keeps its layout coordinates while its child stretches.
    const elastic = root.matches(".panel-navigation,.sidebar-content,.tabs");
    const lens = document.createElement("span");
    if (elastic) {
      lens.className = "selection-lens";
      rail.append(lens);
    }
    let motion: Animation | undefined;
    root.prepend(rail);
    root.dataset.selectionRail = "";
    let frame = 0,
      settleFrame = 0,
      lightTimer = 0,
      stopped = false,
      initial = true,
      measuredValue = value.value;
    const resize = new ResizeObserver(() => queue());
    const state: RailState = {
      value: value.value,
      selector: value.selector,
      queue,
      destroy,
    };
    function measure() {
      frame = 0;
      if (stopped) return;
      const selected = root.querySelector<HTMLElement>(state.selector);
      if (!selected) {
        motion?.cancel();
        rail.hidden = true;
        return;
      }
      // Layout coordinates stay stable during pointer presses and ancestor
      // entrance animations. Visual rectangles would feed those transforms
      // back into the indicator's next size/position.
      const width = selected.offsetWidth,
        height = selected.offsetHeight;
      if (!width || !height) {
        motion?.cancel();
        rail.hidden = true;
        return;
      }
      let x = 0,
        y = 0;
      for (
        let element: HTMLElement | null = selected;
        element && element !== root;
        element = element.offsetParent as HTMLElement | null
      ) {
        x += element.offsetLeft;
        y += element.offsetTop;
      }
      const change = measuredValue !== state.value;
      const animate = change && !initial && elastic && !rail.hidden &&
        motionPreference.value === "full" && document.documentElement.dataset.motion === "full" &&
        !document.hidden && !matchMedia("(prefers-reduced-motion: reduce)").matches;
      const from = animate ? lens.getBoundingClientRect() : undefined;
      const to = animate ? selected.getBoundingClientRect() : undefined;
      if (change) motion?.cancel();
      rail.hidden = false;
      const changes = {
        // Navigation spans the sidebar's content box. A percentage tracks the
        // parent's live width directly, instead of restarting a second width
        // transition on every ResizeObserver notification.
        width: root.classList.contains("sidebar-content") ? "100%" : `${width}px`,
        height: `${height}px`,
        transform: `translate3d(${x}px, ${y}px, 0)`,
      };
      for (const [key, value] of Object.entries(changes))
        if (rail.style.getPropertyValue(key) !== value)
          rail.style.setProperty(key, value);
      if (from && to) motion = moveLens(lens, from, to);
      if (!initial && change) {
        // One small highlight per interaction burst, with no animation loop
        // or forced restart on rapid taps.
        rail.dataset.moving = "true";
        window.clearTimeout(lightTimer);
        lightTimer = window.setTimeout(() => {
          delete rail.dataset.moving;
        }, 360);
      }
      measuredValue = state.value;
      if (initial) {
        initial = false;
        settleFrame = requestAnimationFrame(() => {
          if (!stopped) rail.dataset.ready = "true";
        });
      }
    }
    function queue() {
      if (!stopped && !frame) frame = requestAnimationFrame(measure);
    }
    function destroy() {
      stopped = true;
      motion?.cancel();
      cancelAnimationFrame(frame);
      cancelAnimationFrame(settleFrame);
      window.clearTimeout(lightTimer);
      resize.disconnect();
      window.removeEventListener("resize", queue);
      root.removeEventListener("scroll", queue);
      rail.remove();
      delete root.dataset.selectionRail;
      states.delete(root);
    }
    resize.observe(root);
    root
      .querySelectorAll<HTMLElement>("a, button, [role=tab]")
      .forEach((el) => resize.observe(el));
    window.addEventListener("resize", queue, { passive: true });
    root.addEventListener("scroll", queue, { passive: true });
    void document.fonts?.ready.then(queue);
    states.set(root, state);
    queue();
  },
  updated(root, { value }) {
    const state = states.get(root);
    if (
      state &&
      (state.value !== value.value || state.selector !== value.selector)
    ) {
      const changed = state.value !== value.value;
      state.value = value.value;
      state.selector = value.selector;
      state.queue();
      if (changed)
        root.dispatchEvent(
          new Event("edgesense:selection-change", { bubbles: true }),
        );
    }
  },
  beforeUnmount(root) {
    states.get(root)?.destroy();
  },
};
