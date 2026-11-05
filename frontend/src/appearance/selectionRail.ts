import type { ObjectDirective } from "vue";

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
        rail.hidden = true;
        return;
      }
      // Layout coordinates stay stable during pointer presses and ancestor
      // entrance animations. Visual rectangles would feed those transforms
      // back into the indicator's next size/position.
      const width = selected.offsetWidth,
        height = selected.offsetHeight;
      if (!width || !height) {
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
      if (!initial && measuredValue !== state.value) {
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
      .querySelectorAll<HTMLElement>(".nav-link, button, [role=tab]")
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
