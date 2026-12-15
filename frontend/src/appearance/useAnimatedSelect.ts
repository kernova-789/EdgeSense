import { onBeforeUnmount, onMounted, watch } from "vue";
import { motionPreference } from "./preferences";

interface OpenSelect {
  select: HTMLSelectElement;
  menu: HTMLElement;
  viewport: HTMLElement;
  active: number;
  items: HTMLElement[];
  observer: MutationObserver;
  restore: () => void;
  anchor: DOMRect;
}

/** Keep native form values, labels and validation; animate only the option list. */
export function useAnimatedSelect(route?: () => string) {
  let current: OpenSelect | undefined;
  let observer: MutationObserver | undefined;
  let media: MediaQueryList;
  let sequence = 0;
  const pending = new Map<HTMLElement, () => void>();
  const reduced = () =>
    motionPreference.value === "reduced" || media?.matches || document.hidden;

  function removeMenu(menu: HTMLElement) {
    pending.get(menu)?.();
    menu.remove();
  }

  function close(immediate = false) {
    if (immediate) [...pending.keys()].forEach(removeMenu);
    if (!current) return;
    const state = current;
    current = undefined;
    state.observer.disconnect();
    state.restore();
    if (immediate || reduced() || !state.menu.isConnected) {
      removeMenu(state.menu);
      return;
    }
    state.menu.classList.remove("select-popup-enter");
    state.menu.classList.add("select-popup-leave");
    state.menu.setAttribute("aria-hidden", "true");
    state.menu.style.pointerEvents = "none";
    const finish = (event?: AnimationEvent) => {
      if (
        event &&
        (event.target !== state.menu ||
          event.animationName !== "edge-select-out")
      )
        return;
      clearTimeout(timer);
      state.menu.removeEventListener("animationend", finish);
      state.menu.removeEventListener("animationcancel", finish);
      pending.delete(state.menu);
      state.menu.remove();
    };
    const timer = window.setTimeout(() => finish(), 180);
    pending.set(state.menu, finish);
    state.menu.addEventListener("animationend", finish);
    state.menu.addEventListener("animationcancel", finish);
  }

  function setActive(index: number) {
    if (!current) return;
    const { select, items, viewport } = current;
    if (
      index < 0 ||
      index >= items.length ||
      select.options[index]?.disabled ||
      select.options[index]?.parentElement?.matches("optgroup:disabled")
    )
      return;
    items[current.active]?.removeAttribute("data-active");
    current.active = index;
    const item = items[index]!;
    item.dataset.active = "true";
    select.setAttribute("aria-activedescendant", item.id);
    const top = item.offsetTop,
      bottom = top + item.offsetHeight;
    if (top < viewport.scrollTop + 6) viewport.scrollTop = Math.max(0, top - 6);
    else if (bottom > viewport.scrollTop + viewport.clientHeight - 6)
      viewport.scrollTop = bottom - viewport.clientHeight + 6;
  }

  function move(direction: number, edge = false) {
    if (!current) return;
    const { select } = current;
    const count = select.options.length;
    let index = edge ? (direction > 0 ? -1 : count) : current.active;
    for (let attempts = 0; attempts < count; attempts++) {
      index += direction;
      if (index < 0 || index >= count) return;
      if (
        !select.options[index]?.disabled &&
        !select.options[index]?.parentElement?.matches("optgroup:disabled")
      ) {
        setActive(index);
        return;
      }
    }
  }

  function choose(index: number) {
    if (!current) return;
    const { select } = current;
    const option = select.options[index];
    if (
      !option ||
      option.disabled ||
      option.parentElement?.matches("optgroup:disabled") ||
      select.disabled ||
      !select.isConnected
    )
      return;
    const changed = select.selectedIndex !== index;
    select.selectedIndex = index;
    close();
    select.focus({ preventScroll: true });
    if (changed) {
      select.dispatchEvent(new Event("input", { bubbles: true }));
      select.dispatchEvent(new Event("change", { bubbles: true }));
    }
  }

  function open(select: HTMLSelectElement) {
    if (select.disabled || select.multiple || select.size > 1) return;
    close(true);
    search = "";
    searchAt = 0;
    // A new popup never waits for an old exit animation or retains its layer.
    [...pending.keys()].forEach(removeMenu);
    select.focus({ preventScroll: true });
    const box = select.getBoundingClientRect();
    if (!box.width || !box.height) return;
    const menu = document.createElement("div");
    menu.className = "select-popup";
    const scrollport = document.createElement("div");
    scrollport.className = "select-popup-list";
    scrollport.setAttribute("role", "presentation");
    menu.append(scrollport);
    menu.id = `edgesense-select-${++sequence}`;
    menu.setAttribute("role", "listbox");
    menu.setAttribute("aria-label", "可选项");
    menu.setAttribute(
      "aria-description",
      select.getAttribute("aria-label") || "当前控件的选项",
    );
    menu.setAttribute("data-liquid-ignore", "");
    const attributes = [
      "aria-expanded",
      "aria-controls",
      "aria-activedescendant",
      "data-select-open",
    ].map((name) => [name, select.getAttribute(name)] as const);
    const optionAria = [...select.options].map(
      (option) => [option, option.getAttribute("aria-hidden")] as const,
    );
    optionAria.forEach(([option]) =>
      option.setAttribute("aria-hidden", "true"),
    );
    const restore = () => {
      for (const [name, value] of attributes)
        if (value === null) select.removeAttribute(name);
        else select.setAttribute(name, value);
      for (const [option, value] of optionAria)
        if (value === null) option.removeAttribute("aria-hidden");
        else option.setAttribute("aria-hidden", value);
    };
    select.setAttribute("aria-expanded", "true");
    select.setAttribute("aria-controls", menu.id);
    select.dataset.selectOpen = "true";
    const style = getComputedStyle(select);
    menu.style.font = style.font;
    menu.style.fontSize = style.fontSize;
    const gap = 7,
      margin = 12;
    const viewport = window.visualViewport;
    const left = viewport?.offsetLeft ?? 0,
      top = viewport?.offsetTop ?? 0;
    const width = viewport?.width ?? innerWidth,
      height = viewport?.height ?? innerHeight;
    const below = top + height - box.bottom - gap - margin;
    const above = box.top - top - gap - margin;
    const rowHeight = Math.max(44, parseFloat(style.fontSize) * 1.5 + 20);
    const preferredHeight = Math.min(
      select.options.length * rowHeight + 14,
      340,
    );
    const upwards = below < preferredHeight && above > below;
    const maxHeight = Math.max(24, Math.min(340, upwards ? above : below));
    menu.style.width = `${Math.min(box.width, width - margin * 2)}px`;
    menu.style.setProperty("--select-max-height", `${maxHeight}px`);
    menu.style.left = `${Math.max(left + margin, Math.min(box.left, left + width - margin - Math.min(box.width, width - margin * 2)))}px`;
    if (upwards) menu.style.bottom = `${innerHeight - box.top + gap}px`;
    else menu.style.top = `${box.bottom + gap}px`;
    menu.dataset.direction = upwards ? "up" : "down";
    const center = box.left + box.width / 2 - parseFloat(menu.style.left);
    menu.style.transformOrigin = `${Math.max(0, Math.min(center, parseFloat(menu.style.width)))}px ${upwards ? "bottom" : "top"}`;
    const items = [...select.options].map((option, index) => {
      const item = document.createElement("div");
      item.className = "select-popup-option";
      item.id = `${menu.id}-${index}`;
      item.setAttribute("role", "option");
      item.setAttribute("aria-selected", String(option.selected));
      item.setAttribute(
        "aria-disabled",
        String(
          option.disabled ||
            !!option.parentElement?.matches("optgroup:disabled"),
        ),
      );
      item.textContent = option.label;
      item.addEventListener(
        "pointermove",
        () => {
          if (current?.menu === menu && current.active !== index)
            setActive(index);
        },
        {
          passive: true,
        },
      );
      item.addEventListener("pointerdown", (event) => event.preventDefault());
      item.addEventListener("click", () => {
        if (current?.menu === menu) choose(index);
      });
      scrollport.append(item);
      return item;
    });
    // Popovers share the dialog top layer, so menus are not clipped by a
    // scroller or hidden behind the fixed glass. Older browsers use a portal.
    if (typeof menu.showPopover === "function") {
      menu.setAttribute("popover", "manual");
      (select.closest("dialog[open]") || document.body).append(menu);
      menu.showPopover();
    } else (select.closest("dialog[open]") || document.body).append(menu);
    const changes = new MutationObserver(() => close(true));
    changes.observe(select, {
      attributes: true,
      attributeFilter: ["disabled"],
      childList: true,
      subtree: true,
      characterData: true,
    });
    current = {
      select,
      menu,
      viewport: scrollport,
      active: -1,
      items,
      observer: changes,
      restore,
      anchor: box,
    };
    select.focus({ preventScroll: true });
    setActive(select.selectedIndex);
    if (current.active < 0 || select.selectedOptions[0]?.disabled)
      move(1, true);
    if (!reduced()) menu.classList.add("select-popup-enter");
  }

  function target(event: Event) {
    return event.target instanceof HTMLSelectElement &&
      !event.target.multiple &&
      event.target.size <= 1
      ? event.target
      : null;
  }
  function pointer(event: PointerEvent) {
    const select = target(event);
    if (!select || select.disabled || event.button > 0) return;
    event.preventDefault();
    select.focus({ preventScroll: true });
  }
  function click(event: MouseEvent) {
    const select = target(event);
    if (!select || select.disabled) return;
    event.preventDefault();
    if (current?.select === select) close();
    else open(select);
  }
  function outside(event: PointerEvent) {
    if (
      current &&
      event.target instanceof Node &&
      event.target !== current.select &&
      !current.menu.contains(event.target)
    )
      close();
  }
  let search = "",
    searchAt = 0;
  function keydown(event: KeyboardEvent) {
    const select = target(event);
    if (!select || select.disabled) return;
    const keys = [
      "ArrowDown",
      "ArrowUp",
      "Home",
      "End",
      "Enter",
      " ",
      "Escape",
      "Tab",
    ];
    if (
      !keys.includes(event.key) &&
      !(
        event.key.length === 1 &&
        !event.ctrlKey &&
        !event.altKey &&
        !event.metaKey
      )
    )
      return;
    if (event.key === "Tab") {
      close(true);
      return;
    }
    if (event.key === "Escape") {
      if (current) {
        event.preventDefault();
        event.stopPropagation();
        close();
      }
      return;
    }
    event.preventDefault();
    if (!current || current.select !== select) {
      open(select);
      if (["Enter", " ", "ArrowDown", "ArrowUp"].includes(event.key)) return;
    } else if (["Enter", " "].includes(event.key)) {
      choose(current.active);
      return;
    }
    if (event.key === "ArrowDown") move(1);
    else if (event.key === "ArrowUp") move(-1);
    else if (event.key === "Home") move(1, true);
    else if (event.key === "End") move(-1, true);
    else {
      const time = performance.now();
      search =
        (time - searchAt < 650 ? search : "") + event.key.toLocaleLowerCase();
      searchAt = time;
      const index = [...select.options].findIndex(
        (option) =>
          !option.disabled &&
          option.label.trim().toLocaleLowerCase().startsWith(search),
      );
      if (index >= 0) setActive(index);
    }
  }
  function onScroll(event: Event) {
    if (!current) {
      close(true);
      return;
    }
    if (event.target instanceof Node && current.menu.contains(event.target))
      return;
    const box = current.select.getBoundingClientRect();
    // Focus/scrollIntoView may deliver an already-completed scroll after the
    // menu opens. Dismiss only when its anchor actually moved.
    if (
      Math.abs(box.x - current.anchor.x) > 0.5 ||
      Math.abs(box.y - current.anchor.y) > 0.5
    )
      close(true);
  }
  function reconcile() {
    if (
      current &&
      (!current.select.isConnected ||
        !current.select.getClientRects().length ||
        current.select.disabled)
    )
      close(true);
  }
  function onChange(event: Event) {
    if (current?.select === event.target) close(true);
    else reconcile();
  }
  function preference() {
    if (document.hidden) close(true);
    if (reduced()) {
      current?.menu.classList.remove("select-popup-enter");
      [...pending.keys()].forEach(removeMenu);
    }
  }
  const stop = watch(motionPreference, preference);
  const stopRoute = route
    ? watch(route, () => close(true), { flush: "sync" })
    : undefined;
  onMounted(() => {
    media = matchMedia("(prefers-reduced-motion: reduce)");
    document.addEventListener("pointerdown", pointer, true);
    document.addEventListener("pointerdown", outside, true);
    document.addEventListener("click", click, true);
    document.addEventListener("keydown", keydown, true);
    document.addEventListener("scroll", onScroll, {
      capture: true,
      passive: true,
    });
    document.addEventListener("change", onChange);
    document.addEventListener("visibilitychange", preference);
    window.addEventListener("resize", reconcileResize, { passive: true });
    window.addEventListener("blur", reconcileResize);
    media.addEventListener("change", preference);
    observer = new MutationObserver(reconcile);
    observer.observe(document.body, {
      childList: true,
      subtree: true,
      attributes: true,
      attributeFilter: ["open"],
    });
    window.visualViewport?.addEventListener("resize", reconcileResize, {
      passive: true,
    });
    window.visualViewport?.addEventListener("scroll", reconcileResize, {
      passive: true,
    });
  });
  function reconcileResize() {
    close(true);
  }
  onBeforeUnmount(() => {
    close(true);
    [...pending.keys()].forEach(removeMenu);
    stop();
    stopRoute?.();
    observer?.disconnect();
    document.removeEventListener("pointerdown", pointer, true);
    document.removeEventListener("pointerdown", outside, true);
    document.removeEventListener("click", click, true);
    document.removeEventListener("keydown", keydown, true);
    document.removeEventListener("scroll", onScroll, true);
    document.removeEventListener("change", onChange);
    document.removeEventListener("visibilitychange", preference);
    window.removeEventListener("resize", reconcileResize);
    window.removeEventListener("blur", reconcileResize);
    media?.removeEventListener("change", preference);
    window.visualViewport?.removeEventListener("resize", reconcileResize);
    window.visualViewport?.removeEventListener("scroll", reconcileResize);
  });
}
