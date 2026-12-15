<script setup lang="ts">
import { onMounted, onUnmounted, ref } from "vue";
import { takeDialogOrigin } from "../appearance/dialogOrigin";
import { X } from "lucide-vue-next";

const props = withDefaults(
  defineProps<{
    open: boolean;
    title: string;
    subtitle?: string;
    maxWidth?: string;
  }>(),
  { maxWidth: "560px" },
);

const emit = defineEmits<{ close: [] }>();

const backdrop = ref<HTMLElement>();
let origin: ReturnType<typeof takeDialogOrigin>;

function position(el: Element, opening: boolean) {
  const overlay = el as HTMLElement;
  const panel = overlay.querySelector<HTMLElement>(".modal-panel")!;
  const box = origin?.button.isConnected ? origin.button.getBoundingClientRect() : origin?.box;
  const bounds = overlay.getBoundingClientRect();
  const visible = box && box.width && box.height && box.right > 0 && box.bottom > 0 &&
    box.top < bounds.height && box.left < bounds.width;
  const dx = visible ? box.x + box.width / 2 - bounds.width / 2 : 0;
  const dy = visible ? box.y + box.height / 2 - bounds.height / 2 : 14;
  const sx = visible ? Math.min(1, Math.max(.14, box.width / panel.offsetWidth)) : .96;
  const sy = visible ? Math.min(1, Math.max(.09, box.height / panel.offsetHeight)) : .96;
  overlay.style.setProperty("--source", `translate(${dx}px, ${dy}px) scale(${sx}, ${sy})`);
  overlay.inert = !opening;
  if (opening) panel.focus({ preventScroll: true });
}

function enter(el: Element) {
  origin = takeDialogOrigin();
  position(el, true);
}

function restoreFocus() {
  if (origin?.button.isConnected && !document.querySelector(".modal-backdrop:not([inert])"))
    origin.button.focus({ preventScroll: true });
  origin = undefined;
}

function onKeydown(event: KeyboardEvent) {
  const root = backdrop.value;
  if (!props.open || !root || event.defaultPrevented ||
      root !== [...document.querySelectorAll(".modal-backdrop:not([inert])")].at(-1)) return;
  if (event.key === "Escape") emit("close");
  if (event.key !== "Tab") return;
  const items = [...root.querySelectorAll<HTMLElement>("button, input, select, textarea, a[href], [tabindex]")]
    .filter(el => el.tabIndex >= 0 && !el.matches(":disabled") && el.getClientRects().length);
  const first = items[0], last = items.at(-1);
  if (!first || !last) return;
  if (!items.some(el => el === document.activeElement) ||
      document.activeElement === (event.shiftKey ? first : last)) {
    event.preventDefault();
    (event.shiftKey ? last : first).focus({ preventScroll: true });
  }
}

onMounted(() => window.addEventListener("keydown", onKeydown));
onUnmounted(() => window.removeEventListener("keydown", onKeydown));
</script>

<template>
  <Teleport to="body">
    <Transition name="sheet" appear @enter="enter" @before-leave="position($event, false)" @after-leave="restoreFocus">
      <div
        v-if="open"
        ref="backdrop"
        class="modal-backdrop"
        role="dialog"
        aria-modal="true"
        :aria-label="title"
        @click.self="emit('close')"
      >
        <div class="modal-panel" tabindex="-1" :style="{ maxWidth }">
          <header class="modal-header">
            <div>
              <h3 class="modal-title">{{ title }}</h3>
              <p v-if="subtitle" class="modal-subtitle">{{ subtitle }}</p>
            </div>
            <button
              type="button"
              class="icon-btn"
              aria-label="关闭弹窗"
              @click="emit('close')"
            >
              <X :size="18" />
            </button>
          </header>
          <div class="modal-body">
            <slot />
          </div>
          <footer v-if="$slots.footer" class="modal-footer">
            <slot name="footer" />
          </footer>
        </div>
      </div>
    </Transition>
  </Teleport>
</template>

<style scoped>
.modal-backdrop {
  position: fixed;
  inset: 0;
  z-index: 900;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 20px;
  background: rgba(15, 23, 42, 0.52);
  backdrop-filter: blur(3px);
}
.sheet-enter-active { transition: opacity 290ms ease-out; }
.sheet-leave-active { transition: opacity 195ms ease-in; pointer-events: none; }
.sheet-enter-from, .sheet-leave-to { opacity: 0; }
.sheet-enter-active .modal-panel { transition: transform 290ms cubic-bezier(.18,.8,.27,1.05); }
.sheet-leave-active .modal-panel { transition: transform 195ms cubic-bezier(.48,.02,.72,.8); }
.sheet-enter-from .modal-panel, .sheet-leave-to .modal-panel {
  transform: var(--source, translateY(14px) scale(.96));
}
@media (prefers-reduced-motion: reduce) {
  .modal-backdrop, .modal-backdrop .modal-panel { transition: none; }
}
.modal-panel {
  outline: none;
  width: 100%;
  max-height: calc(100vh - 48px);
  display: flex;
  flex-direction: column;
  background: var(--bg-surface);
  border: 1px solid var(--border);
  border-radius: var(--radius-lg);
  box-shadow: var(--shadow-lg);
  overflow: hidden;
}
.modal-header {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 16px;
  padding: 18px 20px 14px;
  border-bottom: 1px solid var(--border);
}
.modal-title {
  margin: 0;
  font-size: 16px;
  font-weight: 650;
  color: var(--text);
}
.modal-subtitle {
  margin: 4px 0 0;
  font-size: 13px;
  color: var(--muted);
}
.modal-body {
  padding: 18px 20px;
  overflow-y: auto;
  flex: 1;
}
.modal-footer {
  display: flex;
  justify-content: flex-end;
  gap: 10px;
  padding: 14px 20px;
  border-top: 1px solid var(--border);
  background: var(--bg-subtle);
}
.icon-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 44px;
  height: 44px;
  flex: none;
  border-radius: var(--radius-sm);
  border: 1px solid transparent;
  background: transparent;
  color: var(--muted);
  cursor: pointer;
}
.icon-btn:hover {
  background: var(--bg-hover);
  color: var(--text);
}
</style>
