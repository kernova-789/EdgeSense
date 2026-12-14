import { getEventListeners } from "node:events";
import { effectScope, ref } from "vue";
import { afterEach, describe, expect, it, vi } from "vitest";
import { mockClient } from "../../src/api/mock";
import { useSensorTelemetry } from "../../src/telemetry/useSensorTelemetry";
import type { DeviceOperation } from "../../src/telemetry/types";

vi.mock("../../src/api/client", async () => ({
  apiClient: (await import("../../src/api/mock")).mockClient,
}));
vi.mock("../../src/store/appStore", () => ({
  handleWriteError: (error: Error) => error.message,
  notify: vi.fn(),
  refreshSnapshot: vi.fn(),
}));

const running: DeviceOperation = {
  id: "op-1", sensorId: "sensor-1", key: "feature/sensor_raw_capture",
  value: "default", state: "running", message: "", submittedAt: new Date().toISOString(),
};

async function openWorkbench() {
  vi.useFakeTimers();
  const scope = effectScope();
  const sensor = ref("sensor-1");
  const workbench = scope.run(() => useSensorTelemetry(sensor))!;
  await vi.advanceTimersByTimeAsync(0);
  return { scope, sensor, workbench };
}

afterEach(() => {
  vi.restoreAllMocks();
  vi.useRealTimers();
});

describe("传感器工作台任务轮询", () => {
  it("保留最后一次轮询的成功结果，每次等待只挂一个取消监听器", async () => {
    const { scope, workbench } = await openWorkbench();
    const submit = vi.spyOn(mockClient, "submitIioOperation").mockResolvedValue(running);
    let polls = 0;
    vi.spyOn(mockClient, "getIioOperation").mockImplementation(async () =>
      ++polls === 90 ? { ...running, state: "succeeded" } : running,
    );
    const result = workbench.captureRaw();
    await vi.advanceTimersByTimeAsync(450 * 89);
    const signal = submit.mock.calls[0][2]!;
    expect(getEventListeners(signal, "abort")).toHaveLength(1);
    await vi.advanceTimersByTimeAsync(450);
    expect((await result)?.state).toBe("succeeded");
    expect(getEventListeners(signal, "abort")).toHaveLength(0);
    expect(workbench.operationBusy.value).toBe(false);
    scope.stop();
    expect(vi.getTimerCount()).toBe(0);
  });

  it("切换传感器后丢弃旧请求的迟到结果", async () => {
    const { scope, sensor, workbench } = await openWorkbench();
    const previous = await mockClient.telemetry("sensor-1");
    let finish!: (op: DeviceOperation) => void;
    vi.spyOn(mockClient, "submitIioOperation").mockReturnValue(new Promise((resolve) => {
      finish = resolve;
    }));
    const pending = workbench.captureSound();
    sensor.value = "sensor-2";
    await vi.advanceTimersByTimeAsync(0);
    finish({ ...running, state: "succeeded", result: previous });
    expect(await pending).toBeNull();
    expect(workbench.telemetry.value?.sensorId).toBe("sensor-2");
    expect(workbench.lastOperation.value).toBeNull();
    expect(workbench.pendingSound.value).toBeNull();
    expect(workbench.soundCaptureState.value).toBe("idle");
    scope.stop();
  });

  it("模拟交替采集按已启用路线和各自窗口轮转，禁用振动后不再刷新批次", async () => {
    const { scope, workbench } = await openWorkbench();
    const before = workbench.telemetry.value!;
    expect(before.configuration?.sensor.availableSamplingLengths.map((item) => item.samples))
      .toEqual([1024, 2048, 4096, 8192, 16384, 32768]);
    const start = Math.ceil(Date.now() / 3000) * 3000;
    vi.setSystemTime(start);
    const done = await workbench.submitComposite({
      "feature/sensor_feature_duration_ms": "1000",
      "feature/sensor_sound_duration_ms": "2000",
      "feature/sensor_alternating_raw_en": "0",
    });
    expect(done?.result?.acquisition?.route).toBe("feature");
    expect(done?.result?.rawInfo.streaming).toBe(false);
    vi.setSystemTime(start + 10_000);
    await workbench.refresh();
    expect(workbench.telemetry.value?.acquisition?.route).toBe("sound");
    expect(workbench.telemetry.value?.rawBatch?.id).toBe(before.rawBatch?.id);
    scope.stop();
  });
});
