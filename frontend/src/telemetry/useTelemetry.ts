import {
  computed,
  onBeforeUnmount,
  ref,
  shallowRef,
  watch,
  type Ref,
} from "vue";
import { api, isMock } from "../store";
import type { IioOperation, IioWriteRequest, SensorTelemetry } from "./types";
import { validateTelemetry } from "./validation";
import { reuseTelemetrySignals } from "./reuseSignals";
import { iioWriteReason } from "../capabilities";
import { createRecordId } from "../utils/recordId";
import { HttpError } from "../api/http";

/** One in-flight read per page; old sensor responses can never replace a new one. */
export function useTelemetry(sensorId: Ref<string>) {
  const data = shallowRef<SensorTelemetry | null>(null);
  const error = ref("");
  const loading = ref(true);
  const refreshing = ref(false);
  const operation = shallowRef<IioOperation | null>(null);
  const writing = ref(false);
  // An uncertain HTTP outcome keeps its identity. Only an explicit query may
  // retry that same request; a poll, rerender or reconnect never retriggers it.
  const pendingSound = shallowRef<{ request: IioWriteRequest; operationId?: string } | null>(null);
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
    if (key === "feature/sensor_sound_capture" && !isMock) {
      if (value !== "1") return;
      await captureSound();
      return;
    }
    if (busy.value || !data.value || error.value) return;
    const unavailable = iioWriteReason(data.value, key);
    if (unavailable) {
      operation.value = {
        id: "", sensorId: sensorId.value, key, value, state: "failed",
        submittedAt: new Date().toISOString(), message: unavailable,
      };
      return;
    }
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

  async function trackSound(pending: NonNullable<typeof pendingSound.value>) {
    if (busy.value || disposed) return;
    const version = generation;
    const id = sensorId.value;
    commandController = new AbortController();
    const signal = commandController.signal;
    writing.value = true;
    try {
      let current = pending.operationId
        ? await api.iioOperation(id, pending.operationId, signal)
        : await api.writeIio(id, pending.request, signal);
      for (;;) {
        if (version !== generation || disposed || signal.aborted) return;
        if (!current.id || current.sensorId !== id || current.key !== pending.request.key ||
          current.value !== "1" || !["queued", "running", "succeeded", "failed"].includes(current.state) ||
          (current.clientRequestId !== undefined && current.clientRequestId !== pending.request.clientRequestId))
          throw new Error("声音任务的标识或请求不匹配，结果尚未确认。");
        pending.operationId = current.id;
        operation.value = current;
        if (!["queued", "running"].includes(current.state)) break;
        await new Promise<void>((resolve, reject) => {
          const cleanup = () => signal.removeEventListener("abort", abort);
          const timeout = setTimeout(() => { cleanup(); resolve(); }, 700);
          const abort = () => { clearTimeout(timeout); cleanup(); reject(new DOMException("Cancelled", "AbortError")); };
          signal.addEventListener("abort", abort, { once: true });
        });
        current = await api.iioOperation(id, current.id, signal);
      }
      pendingSound.value = null;
      if (current.state === "succeeded") {
        readVersion++;
        controller?.abort();
        clearTimeout(timer);
        refreshing.value = false;
      }
      // Query current telemetry even when an operation includes an older result.
      // A completed task must not put a previous device generation back on screen.
      await refresh();
    } catch (e) {
      if (version === generation && !disposed && !signal.aborted) {
        const rejected = !pending.operationId && e instanceof HttpError && [400, 403, 404, 409, 422, 501].includes(e.status);
        if (rejected) pendingSound.value = null;
        operation.value = {
          id: pending.operationId || "", sensorId: id, key: pending.request.key, value: "1", state: "failed",
          clientRequestId: pending.request.clientRequestId, submittedAt: new Date().toISOString(),
          message: rejected ? `采集请求未被受理。${e.message}` :
            `采集结果尚未确认。${e instanceof Error ? e.message : "网络读取失败。"} 可查询上次请求；不会自动再次触发。`,
        };
      }
    } finally {
      if (version === generation && !disposed) writing.value = false;
    }
  }

  async function captureSound() {
    if (busy.value || pendingSound.value || !data.value || error.value || disposed) return;
    const unavailable = iioWriteReason(data.value, "feature/sensor_sound_capture");
    if (unavailable || !data.value.deviceGeneration) {
      operation.value = { id: "", sensorId: sensorId.value, key: "feature/sensor_sound_capture", value: "1",
        state: "failed", submittedAt: new Date().toISOString(), message: unavailable || "设备代次尚未确认，请刷新状态。" };
      return;
    }
    const pending = { request: { key: "feature/sensor_sound_capture", value: "1",
      expectedRevision: data.value.revision, expectedDeviceGeneration: data.value.deviceGeneration,
      clientRequestId: createRecordId() } };
    pendingSound.value = pending;
    await trackSound(pending);
  }

  async function resumeSound() {
    if (pendingSound.value) await trackSound(pendingSound.value);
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
      pendingSound.value = null;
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
  return { data, error, loading, refreshing, operation, busy, refresh, write,
    captureSound, resumeSound, pendingSound };
}
