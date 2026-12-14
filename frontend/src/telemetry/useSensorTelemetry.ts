import { computed, onUnmounted, ref, watch, type Ref } from "vue";
import { apiClient } from "../api/client";
import { handleWriteError, notify, refreshSnapshot } from "../store/appStore";
import { reuseTelemetrySignals } from "./reuseSignals";
import {
  clearPendingSoundCapture,
  findPendingSoundCapture,
  matchingSoundBatch,
  pendingSoundCaptureMatches,
  savePendingSoundCapture,
  type PendingSoundCapture,
} from "./sound";
import {
  validSoundBatch,
  type DeviceOperation,
  type IioOperationRequest,
  type SensorTelemetry,
  type SoundBatch,
} from "./types";

function requestId(prefix: string): string {
  const random =
    typeof crypto !== "undefined" && "randomUUID" in crypto
      ? crypto.randomUUID()
      : `${Date.now()}-${Math.random().toString(16).slice(2, 10)}`;
  return `${prefix}-${random}`;
}

export function useSensorTelemetry(sensorId: Ref<string>) {
  const telemetry = ref<SensorTelemetry | null>(null);
  const loading = ref(true);
  const error = ref("");
  const lastOperation = ref<DeviceOperation | null>(null);
  const operationBusy = ref(false);
  const operationError = ref("");

  // Sound capture dedicated recovery state
  const pendingSound = ref<PendingSoundCapture | null>(null);
  const soundCaptureState = ref<"idle" | "running" | "succeeded" | "failed">("idle");
  const soundCaptureMessage = ref("");
  const capturedSoundBatch = ref<SoundBatch | null>(null);

  let timer: ReturnType<typeof setTimeout> | undefined;
  let pendingFetch: AbortController | undefined;
  let opAbort: AbortController | undefined;
  let stopped = false;

  const isStale = computed(() => {
    const t = telemetry.value;
    if (!t) return false;
    return !t.online || !t.featureMeta.fresh;
  });

  function applyTelemetry(incoming: SensorTelemetry) {
    telemetry.value = reuseTelemetrySignals(telemetry.value, incoming);
    if (incoming.soundBatch && validSoundBatch(incoming.soundBatch)) {
      if (!capturedSoundBatch.value || incoming.soundBatch.at >= capturedSoundBatch.value.at) {
        capturedSoundBatch.value = incoming.soundBatch;
      }
    }
    const pending = pendingSound.value;
    if (pending && pendingSoundCaptureMatches(pending, incoming)) {
      const matched = matchingSoundBatch(pending, incoming);
      if (matched) {
        capturedSoundBatch.value = matched;
        soundCaptureState.value = "succeeded";
        soundCaptureMessage.value = `声音批次 ${matched.id} 已完成采集`;
        clearPendingSoundCapture(pending.sensorId);
        pendingSound.value = null;
      }
    }
  }

  async function fetchOnce(silent = false) {
    const id = sensorId.value;
    if (!id || stopped) return;
    pendingFetch?.abort();
    const controller = new AbortController();
    pendingFetch = controller;
    if (!silent && !telemetry.value) loading.value = true;
    try {
      const data = await apiClient.telemetry(id, controller.signal);
      if (!controller.signal.aborted && sensorId.value === id) {
        applyTelemetry(data);
        error.value = "";
      }
    } catch (err) {
      if (!controller.signal.aborted && sensorId.value === id) {
        error.value = err instanceof Error ? err.message : "读取传感器遥测失败";
      }
    } finally {
      if (pendingFetch === controller) {
        pendingFetch = undefined;
        loading.value = false;
      }
    }
  }

  function scheduleNext() {
    clearTimeout(timer);
    if (stopped || (typeof document !== "undefined" && document.hidden)) return;
    timer = setTimeout(async () => {
      await fetchOnce(true);
      scheduleNext();
    }, 1000);
  }

  async function pollOperationUntilDone(
    id: string,
    op: DeviceOperation,
    signal: AbortSignal,
  ): Promise<DeviceOperation> {
    let current = op;
    for (let attempt = 0; attempt < 90; attempt += 1) {
      if (current.state === "succeeded" || current.state === "failed") {
        return current;
      }
      await new Promise<void>((resolve, reject) => {
        const t = setTimeout(resolve, 450);
        signal.addEventListener(
          "abort",
          () => {
            clearTimeout(t);
            reject(new DOMException("已取消", "AbortError"));
          },
          { once: true },
        );
      });
      current = await apiClient.getIioOperation(id, current.id, signal);
      lastOperation.value = current;
    }
    throw new Error("等待设备任务结果超时，请刷新设备状态确认。");
  }

  async function runOperation(
    buildPayload: (current: SensorTelemetry) => IioOperationRequest,
    successToast?: string,
  ): Promise<DeviceOperation | null> {
    const current = telemetry.value;
    if (!current) {
      notify("尚未获取传感器当前遥测状态，请稍后再试。", "warn");
      return null;
    }
    opAbort?.abort();
    const controller = new AbortController();
    opAbort = controller;
    operationBusy.value = true;
    operationError.value = "";
    try {
      const payload = buildPayload(current);
      const submitted = await apiClient.submitIioOperation(
        current.sensorId,
        payload,
        controller.signal,
      );
      lastOperation.value = submitted;
      const done = await pollOperationUntilDone(current.sensorId, submitted, controller.signal);
      lastOperation.value = done;
      if (done.result) {
        applyTelemetry(done.result);
      } else {
        await fetchOnce(true);
      }
      void refreshSnapshot(true);
      if (done.state === "failed") {
        const msg = done.report?.error?.message || done.message || "设备操作执行失败";
        operationError.value = msg;
        notify(msg, "danger", 6000);
      } else {
        notify(successToast || done.message || "设备操作已完成", "ok");
      }
      return done;
    } catch (err) {
      if (!controller.signal.aborted) {
        const msg = handleWriteError(err, "设备操作提交失败");
        operationError.value = msg;
      }
      return null;
    } finally {
      if (opAbort === controller) {
        opAbort = undefined;
        operationBusy.value = false;
      }
    }
  }

  async function submitSingle(key: string, value: string, successToast?: string) {
    return runOperation(
      (current) => ({
        key,
        value,
        expectedRevision: current.revision,
        expectedDeviceGeneration: current.deviceGeneration || "",
        clientRequestId: requestId("iio"),
      }),
      successToast,
    );
  }

  async function submitComposite(settings: Record<string, string>, successToast?: string) {
    return runOperation(
      (current) => ({
        settings,
        expectedRevision: current.revision,
        expectedDeviceGeneration: current.deviceGeneration || "",
        clientRequestId: requestId("cfg"),
      }),
      successToast,
    );
  }

  async function captureFeature() {
    return submitSingle("feature/sensor_feature_capture", "1", "单次特征快照采集完成");
  }

  async function captureRaw(samples: string = "default") {
    return submitSingle(
      "feature/sensor_raw_capture",
      samples,
      samples === "default"
        ? "手动原始振动批次采集完成"
        : `手动原始振动采集完成（${samples} 点）`,
    );
  }

  async function captureSound(reusePending?: PendingSoundCapture | null) {
    const current = telemetry.value;
    if (!current || current.model !== "xyzs") return null;

    const record: PendingSoundCapture =
      reusePending && pendingSoundCaptureMatches(reusePending, current)
        ? reusePending
        : {
            sensorId: current.sensorId,
            revision: current.revision,
            deviceGeneration: current.deviceGeneration || "",
            clientRequestId: requestId("sound"),
            submittedAt: new Date().toISOString(),
          };

    savePendingSoundCapture(record);
    pendingSound.value = record;
    soundCaptureState.value = "running";
    soundCaptureMessage.value = "正在通过 RS485 采集 4096 点声音波形…";

    opAbort?.abort();
    const controller = new AbortController();
    opAbort = controller;
    operationBusy.value = true;
    operationError.value = "";

    try {
      let op: DeviceOperation;
      if (record.operationId) {
        op = await apiClient.getIioOperation(current.sensorId, record.operationId, controller.signal);
      } else {
        op = await apiClient.submitIioOperation(
          current.sensorId,
          {
            key: "feature/sensor_sound_capture",
            value: "1",
            expectedRevision: record.revision,
            expectedDeviceGeneration: record.deviceGeneration,
            clientRequestId: record.clientRequestId,
          },
          controller.signal,
        );
        const updated: PendingSoundCapture = { ...record, operationId: op.id };
        savePendingSoundCapture(updated);
        pendingSound.value = updated;
      }
      lastOperation.value = op;
      const done = await pollOperationUntilDone(current.sensorId, op, controller.signal);
      lastOperation.value = done;

      if (done.state === "succeeded") {
        if (done.result) applyTelemetry(done.result);
        else await fetchOnce(true);
        const matched =
          (done.result?.soundBatch && validSoundBatch(done.result.soundBatch)
            ? done.result.soundBatch
            : null) ??
          (telemetry.value ? matchingSoundBatch({ ...record, operationId: done.id }, telemetry.value) : null);
        if (matched) {
          capturedSoundBatch.value = matched;
        }
        clearPendingSoundCapture(current.sensorId);
        pendingSound.value = null;
        soundCaptureState.value = "succeeded";
        soundCaptureMessage.value = done.message || "声音批次采集完成（4096 点 @ 16 kHz）";
        notify(soundCaptureMessage.value, "ok");
      } else {
        clearPendingSoundCapture(current.sensorId);
        pendingSound.value = null;
        soundCaptureState.value = "failed";
        const msg = done.report?.error?.message || done.message || "声音采集失败";
        soundCaptureMessage.value = msg;
        operationError.value = msg;
        notify(msg, "danger", 6000);
      }
      void refreshSnapshot(true);
      return done;
    } catch (err) {
      if (!controller.signal.aborted) {
        const msg = handleWriteError(err, "声音采集请求失败");
        soundCaptureState.value = "failed";
        soundCaptureMessage.value = msg;
        operationError.value = msg;
      }
      return null;
    } finally {
      if (opAbort === controller) {
        opAbort = undefined;
        operationBusy.value = false;
      }
    }
  }

  function discardPendingSound() {
    if (pendingSound.value) {
      clearPendingSoundCapture(pendingSound.value.sensorId);
      pendingSound.value = null;
    }
    soundCaptureState.value = "idle";
    soundCaptureMessage.value = "";
  }

  watch(
    sensorId,
    (nextId) => {
      clearTimeout(timer);
      pendingFetch?.abort();
      opAbort?.abort();
      telemetry.value = null;
      capturedSoundBatch.value = null;
      lastOperation.value = null;
      operationError.value = "";
      error.value = "";
      loading.value = true;
      pendingSound.value = nextId ? findPendingSoundCapture(nextId) : null;
      soundCaptureState.value = "idle";
      soundCaptureMessage.value = "";
      if (nextId) {
        void fetchOnce(false).then(scheduleNext);
      }
    },
    { immediate: true },
  );

  const onVisibility = () => {
    if (document.hidden) {
      clearTimeout(timer);
      pendingFetch?.abort();
    } else {
      void fetchOnce(true).then(scheduleNext);
    }
  };
  if (typeof document !== "undefined") {
    document.addEventListener("visibilitychange", onVisibility);
  }

  onUnmounted(() => {
    stopped = true;
    clearTimeout(timer);
    pendingFetch?.abort();
    opAbort?.abort();
    if (typeof document !== "undefined") {
      document.removeEventListener("visibilitychange", onVisibility);
    }
  });

  return {
    telemetry,
    loading,
    error,
    isStale,
    operationBusy,
    operationError,
    lastOperation,
    pendingSound,
    soundCaptureState,
    soundCaptureMessage,
    capturedSoundBatch,
    refresh: () => fetchOnce(false),
    submitSingle,
    submitComposite,
    captureFeature,
    captureRaw,
    captureSound,
    discardPendingSound,
  };
}
