import { reactive } from "vue";
import type { Snapshot } from "./domain";
import { mockApi } from "./api/mock";
import { httpApi } from "./api/http";
import { applyColorTheme } from "./appearance/preferences";
import { guardDeviceApi, serviceActionReason, type ServiceAction } from "./capabilities";

export const isMock = import.meta.env.VITE_DATA_SOURCE !== "http";
function readTheme(): "light" | "dark" {
  try {
    return localStorage.getItem("edgesense-theme") === "dark"
      ? "dark"
      : "light";
  } catch {
    return "light";
  }
}
export const store = reactive({
  data: null as Snapshot | null,
  loading: true,
  error: "",
  syncing: true,
  now: Date.now(),
  connectionChecks: {} as Record<string, string>,
  toasts: [] as { id: number; text: string; kind: "success" | "error" }[],
  theme: readTheme(),
});
export const api = isMock ? mockApi : guardDeviceApi(httpApi, () => store.data?.serviceCapabilities);
export function capabilityReason(action: ServiceAction): string {
  return serviceActionReason(store.data?.serviceCapabilities, action, isMock);
}
export function notify(text: string, kind: "success" | "error" = "success") {
  const id = Date.now() + Math.random();
  store.toasts.push({ id, text, kind });
  setTimeout(() => {
    store.toasts = store.toasts.filter((t) => t.id !== id);
  }, 4500);
}
export function setTheme(theme: "light" | "dark") {
  store.theme = theme;
  document.documentElement.dataset.theme = theme;
  applyColorTheme(theme);
  try {
    localStorage.setItem("edgesense-theme", theme);
  } catch {
    /* Theme still applies in-memory. */
  }
}
setTheme(store.theme);
let unsubscribe: (() => void) | undefined;
let generation = 0;
let ageTimer: ReturnType<typeof setInterval> | undefined;
export async function initialize() {
  const version = ++generation;
  unsubscribe?.();
  clearInterval(ageTimer);
  ageTimer = setInterval(() => {
    if (!document.hidden) store.now = Date.now();
  }, 3000);
  store.loading = true;
  store.error = "";
  try {
    const snapshot = await api.snapshot();
    if (version !== generation) return;
    store.data = snapshot;
    store.now = Date.now();
    store.syncing = true;
    unsubscribe = api.subscribe(
      (data) => {
        store.now = Date.now();
        store.data = data;
        store.syncing = true;
        store.error = "";
      },
      (error) => {
        store.syncing = false;
        store.error = error instanceof Error ? error.message : "连接已中断";
      },
    );
  } catch (error) {
    if (version !== generation) return;
    store.syncing = false;
    store.error = error instanceof Error ? error.message : "无法连接服务";
  } finally {
    if (version === generation) store.loading = false;
  }
}
export async function perform(
  action: () => Promise<Snapshot>,
  message?: string,
) {
  try {
    store.data = await action();
    if (message) notify(message);
    return true;
  } catch (error) {
    notify(
      error instanceof Error ? error.message : "操作失败，请重试",
      "error",
    );
    return false;
  }
}
export function downloadJson(name: string, value: unknown) {
  const url = URL.createObjectURL(
    new Blob([JSON.stringify(value, null, 2)], {
      type: "application/json;charset=utf-8",
    }),
  );
  const link = document.createElement("a");
  link.href = url;
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

if (import.meta.hot)
  import.meta.hot.dispose(() => {
    unsubscribe?.();
    clearInterval(ageTimer);
  });
