import { computed, reactive, ref } from "vue";
import { apiClient, HttpError, isMockMode } from "../api/client";
import type {
  AppSnapshot,
  HealthReady,
  HistoryStatus,
  MonitoringState,
} from "../api/types";
import { applyColorTheme } from "../appearance/preferences";

export type ThemeMode = "light" | "dark";

export interface ToastMessage {
  id: number;
  tone: "ok" | "info" | "warn" | "danger";
  text: string;
}

const THEME_KEY = "edgesense-theme";

function readTheme(): ThemeMode {
  try {
    return window.localStorage.getItem(THEME_KEY) === "dark" ? "dark" : "light";
  } catch {
    return "light";
  }
}

export const snapshot = ref<AppSnapshot | null>(null);
export const healthReady = ref<HealthReady | null>(null);
export const historyStatus = ref<HistoryStatus | null>(null);
export const monitoringState = ref<MonitoringState | null>(null);
export const loadingSnapshot = ref(false);
export const connectionError = ref("");
export const operatorModalOpen = ref(false);
export const toasts = ref<ToastMessage[]>([]);

export const uiPrefs = reactive<{
  theme: ThemeMode;
}>({
  theme: readTheme(),
});

let toastSeq = 1;

export function notify(
  text: string,
  tone: ToastMessage["tone"] = "info",
  durationMs = 4200,
) {
  const id = toastSeq++;
  toasts.value = [...toasts.value.slice(-3), { id, tone, text }];
  if (durationMs > 0) {
    setTimeout(() => {
      toasts.value = toasts.value.filter((t) => t.id !== id);
    }, durationMs);
  }
}

export function dismissToast(id: number) {
  toasts.value = toasts.value.filter((t) => t.id !== id);
}

export function applyTheme(mode: ThemeMode) {
  uiPrefs.theme = mode;
  if (typeof document !== "undefined") {
    document.documentElement.dataset.theme = mode;
    applyColorTheme(mode);
  }
  try {
    window.localStorage.setItem(THEME_KEY, mode);
  } catch {
    // ignore private browsing quota errors
  }
}

export function setTheme(mode: ThemeMode) {
  applyTheme(mode);
}

export function toggleTheme() {
  applyTheme(uiPrefs.theme === "dark" ? "light" : "dark");
}

// Apply saved theme & palette immediately on module load
if (typeof document !== "undefined") {
  applyTheme(uiPrefs.theme);
}

export function openOperatorAuth() {
  operatorModalOpen.value = true;
}

export function handleWriteError(error: unknown, fallback = "操作失败"): string {
  if (error instanceof HttpError && (error.status === 403 || error.code === "operator_required")) {
    operatorModalOpen.value = true;
    const msg = error.message || "该操作需要操作员授权令牌，请在弹窗中完成验证。";
    notify(msg, "warn", 6000);
    return msg;
  }
  const msg = error instanceof Error ? error.message : fallback;
  notify(msg, "danger", 5500);
  return msg;
}

export const activeAlarmsCount = computed(
  () =>
    snapshot.value?.alarms.filter(
      (a) => a.condition === "active" && !a.acknowledged,
    ).length ?? 0,
);

export const onlineSensorsCount = computed(
  () => snapshot.value?.sensors.filter((s) => s.online).length ?? 0,
);

export const isWriteProtected = computed(
  () => monitoringState.value?.writeProtected ?? false,
);

let started = false;
let snapshotTimer: ReturnType<typeof setTimeout> | undefined;
let systemTimer: ReturnType<typeof setTimeout> | undefined;
let snapshotPending: AbortController | undefined;
let systemPending: AbortController | undefined;

export async function refreshSnapshot(silent = false) {
  snapshotPending?.abort();
  const controller = new AbortController();
  snapshotPending = controller;
  if (!silent && !snapshot.value) loadingSnapshot.value = true;
  try {
    const data = await apiClient.snapshot(controller.signal);
    if (!controller.signal.aborted) {
      snapshot.value = data;
      connectionError.value = "";
    }
  } catch (error) {
    if (!controller.signal.aborted) {
      connectionError.value =
        error instanceof Error ? error.message : "无法连接到 EdgeSense 后端服务。";
    }
  } finally {
    if (snapshotPending === controller) {
      snapshotPending = undefined;
      loadingSnapshot.value = false;
    }
  }
}

export async function refreshSystemStatus(includeHealthProbe = true) {
  systemPending?.abort();
  const controller = new AbortController();
  systemPending = controller;
  try {
    const [readyRes, historyRes, monitoringRes] = await Promise.allSettled([
      includeHealthProbe ? apiClient.healthReady(controller.signal) : Promise.resolve(healthReady.value),
      apiClient.historyStatus(controller.signal),
      apiClient.monitoringState(controller.signal),
    ]);
    if (controller.signal.aborted) return;
    if (readyRes.status === "fulfilled" && readyRes.value) healthReady.value = readyRes.value;
    if (historyRes.status === "fulfilled") historyStatus.value = historyRes.value;
    if (monitoringRes.status === "fulfilled") monitoringState.value = monitoringRes.value;
  } finally {
    if (systemPending === controller) systemPending = undefined;
  }
}

export function applySnapshot(next: AppSnapshot) {
  snapshot.value = next;
  connectionError.value = "";
}

export function startAppPolling() {
  applyTheme(uiPrefs.theme);
  if (started) return;
  started = true;

  const scheduleSnapshot = () => {
    clearTimeout(snapshotTimer);
    if (typeof document !== "undefined" && document.hidden) return;
    snapshotTimer = setTimeout(async () => {
      await refreshSnapshot(true);
      scheduleSnapshot();
    }, 3000);
  };

  const scheduleSystem = () => {
    clearTimeout(systemTimer);
    if (typeof document !== "undefined" && document.hidden) return;
    systemTimer = setTimeout(async () => {
      await refreshSystemStatus(false);
      scheduleSystem();
    }, 10_000);
  };

  void refreshSnapshot(false).then(scheduleSnapshot);
  void refreshSystemStatus(true).then(scheduleSystem);

  if (typeof document !== "undefined") {
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) {
        clearTimeout(snapshotTimer);
        clearTimeout(systemTimer);
        snapshotPending?.abort();
        systemPending?.abort();
      } else {
        void refreshSnapshot(true).then(scheduleSnapshot);
        void refreshSystemStatus(false).then(scheduleSystem);
      }
    });
  }
}

export { isMockMode };
