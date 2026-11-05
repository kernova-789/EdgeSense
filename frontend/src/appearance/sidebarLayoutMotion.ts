import { nextTick, onBeforeUnmount, onMounted, watch, type Ref } from "vue";
import { motionPreference } from "./preferences";

/** Reflow the dense overview once; interpolate its inner content while the
 * native main keeps its right padding and max-width centering throughout. */
export function useSidebarLayoutMotion(workspace: Ref<HTMLElement | null>) {
  let animation: Animation | undefined;
  let version = 0;
  let disposed = false;
  let settleTimer = 0;
  const motionQuery = matchMedia("(prefers-reduced-motion: reduce)");

  function reduced() {
    const { motion, motionPaused } = document.documentElement.dataset;
    return motion === "reduced" || motionPaused === "true" ||
      motionQuery.matches;
  }

  function clear() {
    version++;
    window.clearTimeout(settleTimer);
    settleTimer = 0;
    animation?.cancel();
    animation = undefined;
    workspace.value?.classList.remove("sidebar-layout-motion");
    workspace.value?.style.removeProperty("--workspace-scrollbar");
    workspace.value?.style.removeProperty("--workspace-content-max");
    workspace.value?.style.removeProperty("--workspace-content-inset");
    delete document.documentElement.dataset.sidebarMotion;
  }

  async function changeLayout(change: () => void, overview: boolean) {
    const scroller = workspace.value;
    const main = scroller?.querySelector<HTMLElement>("#workspace-content");
    const content = main?.querySelector<HTMLElement>("#workspace-page-body");
    if (!scroller || !main || !content || reduced() || document.hidden) {
      clear();
      change();
      return;
    }
    if (!overview) {
      clear();
      const duration = parseFloat(getComputedStyle(scroller).getPropertyValue("--sidebar-duration"));
      document.documentElement.dataset.sidebarMotion = "true";
      change();
      settleTimer = window.setTimeout(clear, duration + 50);
      return;
    }

    // On reversal, reuse the displayed width. The right-anchored inner layer
    // keeps cards and the date aligned with main's unscaled native padding.
    const from = content.getBoundingClientRect();
    const currentVersion = ++version;
    animation?.cancel();
    animation = undefined;
    const mainStyle = getComputedStyle(main);
    scroller.style.setProperty("--workspace-scrollbar", `${scroller.offsetWidth - scroller.clientWidth}px`);
    scroller.style.setProperty("--workspace-content-max", mainStyle.maxWidth);
    scroller.style.setProperty("--workspace-content-inset", `${parseFloat(mainStyle.paddingLeft) + parseFloat(mainStyle.paddingRight)}px`);
    scroller.classList.add("sidebar-layout-motion");
    document.documentElement.dataset.sidebarMotion = "true";
    change();
    await nextTick();
    if (disposed || currentVersion !== version) return;
    const to = content.getBoundingClientRect();
    if (!to.width || reduced()) {
      clear();
      return;
    }
    const style = getComputedStyle(scroller);
    const duration = Number.parseFloat(style.getPropertyValue("--sidebar-duration"));
    const easing = style.getPropertyValue("--sidebar-ease").trim();
    animation = content.animate([
      { transform: `translateY(${from.top - to.top}px) scaleX(${from.width / to.width})` },
      { transform: "none" },
    ], { duration, easing });
    const finish = () => {
      if (currentVersion === version) clear();
    };
    animation.onfinish = finish;
    animation.oncancel = finish;
  }

  const onMotionChange = () => { if (reduced()) clear(); };
  const onVisibility = () => { if (document.hidden) clear(); };
  watch(motionPreference, onMotionChange);
  onMounted(() => {
    motionQuery.addEventListener("change", onMotionChange);
    document.addEventListener("visibilitychange", onVisibility);
  });
  onBeforeUnmount(() => {
    disposed = true;
    clear();
    motionQuery.removeEventListener("change", onMotionChange);
    document.removeEventListener("visibilitychange", onVisibility);
  });
  return { changeLayout, clear };
}
