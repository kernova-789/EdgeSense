import { onMounted, onUnmounted } from "vue";

interface Origin {
  button: HTMLElement;
  box: DOMRect;
  time: number;
}
let latest: Origin | undefined;

// Remember the click before a route change can remove its source button.
export function useDialogOrigin() {
  function record(event: MouseEvent) {
    const button = event.target instanceof Element
      ? event.target.closest<HTMLElement>("button, a[href], [role=button]") : null;
    latest = button ? { button, box: button.getBoundingClientRect(), time: performance.now() } : undefined;
  }
  onMounted(() => document.addEventListener("click", record, true));
  onUnmounted(() => {
    latest = undefined;
    document.removeEventListener("click", record, true);
  });
}

export function takeDialogOrigin() {
  const source = latest;
  latest = undefined;
  return source && performance.now() - source.time < 650 ? source : undefined;
}
