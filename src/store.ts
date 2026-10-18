import { reactive } from "vue";
import type { Snapshot } from "./domain";
import { mockApi } from "./api/mock";
import { httpApi } from "./api/http";
import { applyColorTheme } from "./appearance/preferences";

export const isMock = import.meta.env.VITE_DATA_SOURCE !== "http";
export const api = isMock ? mockApi : httpApi;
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
  toasts: [] as { id: number; text: string; kind: "success" | "error" }[],
  theme: readTheme(),
});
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
export async function initialize() {
  unsubscribe?.();
  store.loading = true;
  store.error = "";
  try {
    store.data = await api.snapshot();
    store.syncing = true;
    unsubscribe = api.subscribe(
      (data) => {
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
    store.syncing = false;
    store.error = error instanceof Error ? error.message : "无法连接服务";
  } finally {
    store.loading = false;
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
