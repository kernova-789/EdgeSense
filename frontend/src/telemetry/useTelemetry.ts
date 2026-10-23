import {
  computed,
  onBeforeUnmount,
  ref,
  shallowRef,
  watch,
  type Ref,
} from "vue";
import { api, isMock } from "../store";
import type { IioOperation, SensorTelemetry } from "./types";
import { validateTelemetry } from "./validation";
import { reuseTelemetrySignals } from "./reuseSignals";

/** One in-flight read per page; old sensor responses can never replace a new one. */
export function useTelemetry(sensorId: Ref<string>) {
  const data = shallowRef<SensorTelemetry | null>(null);
  const error = ref("");
  const loading = ref(true);
  const refreshing = ref(false);
  const operation = shallowRef<IioOperation | null>(null);
  const writing = ref(false);
  const busy = computed(
    () =>
      writing.value ||
      operation.value?.state === "running" ||
      operation.value?.state === "queued",
  );
  let generation = 0;
  let readVersion = 0;
  let disposed = false;
  let timer: ReturnType<typeof setTimeout> | undefined;
  let controller: AbortController | undefined;
  let commandController: AbortController | undefined;

  async function refresh() {
    if (disposed || document.hidden || refreshing.value || !sensorId.value)
      return;
    clearTimeout(timer);
    const version = generation;
    const readToken = ++readVersion;
    const id = sensorId.value;
    controller = new AbortController();
    refreshing.value = true;
    try {
      const result = validateTelemetry(
        await api.telemetry(id, controller.signal),
      );
      if (version === generation && readToken === readVersion && !disposed) {
        if (result.sensorId !== id)
          throw new Error("服务返回了其他传感器的数据，已拒绝显示。");
        if (
          !["xyzs", "xyz"].includes(result.model) ||
          !result.attributes ||
          !Array.isArray(result.features) ||
          !Number.isFinite(Date.parse(result.receivedAt))
        )
          throw new Error("传感器数据格式不完整，请检查服务端接口。");
        if (result.source !== (isMock ? "mock" : "device"))
          throw new Error("遥测数据来源与当前连接模式不匹配，已拒绝显示。");
        data.value = reuseTelemetrySignals(data.value, result);
        error.value = "";
      }
    } catch (e) {
      if (
        version === generation &&
        readToken === readVersion &&
        !disposed &&
        !controller.signal.aborted
      )
        error.value = e instanceof Error ? e.message : "无法读取传感器状态";
    } finally {
      if (version === generation && readToken === readVersion && !disposed) {
        refreshing.value = false;
        loading.value = false;
        if (!document.hidden) timer = setTimeout(() => void refresh(), 1000);
      }
    }
  }

  async function write(key: string, value: string) {
    if (busy.value || !data.value || error.value) return;
    const version = generation;
    const id = sensorId.value;
    commandController = new AbortController();
    const signal = commandController.signal;
    writing.value = true;
    operation.value = null;
    try {
      let current = await api.writeIio(
        id,
        { key, value, expectedRevision: data.value.revision },
        signal,
      );
      if (version !== generation || disposed) return;
      if (current.sensorId !== id) throw new Error("任务传感器标识不匹配。");
      operation.value = current;
      // Configuration is a background task: a baud change can exceed 8 seconds.
      while (["queued", "running"].includes(current.state) && !signal.aborted) {
        await new Promise<void>((resolve, reject) => {
          const cleanup = () => signal.removeEventListener("abort", abort);
          const timeout = setTimeout(() => {
            cleanup();
            resolve();
          }, 700);
          const abort = () => {
            clearTimeout(timeout);
            cleanup();
            reject(new DOMException("Cancelled", "AbortError"));
          };
          signal.addEventListener("abort", abort, { once: true });
        });
        current = await api.iioOperation(id, current.id, signal);
        if (version !== generation || disposed) return;
        if (current.sensorId !== id) throw new Error("任务传感器标识不匹配。");
        operation.value = current;
      }
      if (current.state === "succeeded") {
        // A pre-write GET cannot replace the confirmed readback, even when a
        // transport ignores abort. Its callbacks also cannot schedule a poll.
        readVersion++;
        controller?.abort();
        clearTimeout(timer);
        refreshing.value = false;
        if (current.result?.sensorId === id)
          data.value = reuseTelemetrySignals(
            data.value,
            validateTelemetry(current.result),
          );
        await refresh();
      }
    } catch (e) {
      if (version === generation && !disposed && !signal.aborted) {
        operation.value = {
          id: "",
          sensorId: id,
          key,
          value,
          state: "failed",
          submittedAt: new Date().toISOString(),
          message:
            e instanceof Error
              ? e.message
              : "写入失败，请重新读取确认当前状态。",
        };
      }
    } finally {
      if (version === generation && !disposed) writing.value = false;
    }
  }

  const visibility = () => {
    if (document.hidden) {
      clearTimeout(timer);
      controller?.abort();
    } else void refresh();
  };
  document.addEventListener("visibilitychange", visibility);
  watch(
    sensorId,
    () => {
      generation++;
      controller?.abort();
      commandController?.abort();
      clearTimeout(timer);
      data.value = null;
      error.value = "";
      operation.value = null;
      loading.value = true;
      refreshing.value = false;
      writing.value = false;
      if (sensorId.value) void refresh();
      else loading.value = false;
    },
    { immediate: true },
  );
  onBeforeUnmount(() => {
    disposed = true;
    generation++;
    controller?.abort();
    commandController?.abort();
    clearTimeout(timer);
    document.removeEventListener("visibilitychange", visibility);
  });
  return { data, error, loading, refreshing, operation, busy, refresh, write };
}
