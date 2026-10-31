import { describe, expect, it } from "vitest";
import { reuseTelemetrySignals } from "../../src/telemetry/reuseSignals";
import { validRawBatch, type SensorTelemetry } from "../../src/telemetry/types";

function snapshot(): SensorTelemetry {
  return {
    sensorId: "sensor-1",
    source: "device",
    model: "xyzs",
    revision: "r1",
    receivedAt: "2026-10-21T00:00:01Z",
    mapping: {
      featureDevice: "iio:device1",
      rawDevice: "iio:device2",
      featureName: "ssf_mems_xyzs",
      rawName: "ssf_mems_xyzs_raw",
    },
    attributes: {
      "feature/sensor_online": { value: "1", at: "2026-10-21T00:00:01Z" },
    },
    features: [
      { at: "2026-10-21T00:00:00Z", values: { temp: 40, accel_x_rms: 1.25 } },
    ],
    rawBatch: {
      id: "batch-1",
      at: "2026-10-21T00:00:00Z",
      sampleRate: 5333.4,
      expectedSamples: 1024,
      complete: true,
      unit: "m/s²",
      axes: {
        x: Array(1024).fill(1),
        y: Array(1024).fill(2),
        z: Array(1024).fill(3),
      },
      quality: {
        sequenceGaps: 0,
        crcErrors: 0,
        bufferDrops: 0,
        ignoredBytes: 0,
        drainSequenceGaps: 0,
        drainCrcErrors: 0,
      },
    },
  };
}

describe("重复遥测响应复用曲线输入", () => {
  it("重复 JSON 不重建信号，但最新状态、错误、版本及读回时间仍生效", () => {
    const previous = snapshot();
    const incoming = structuredClone(previous);
    incoming.receivedAt = "2026-10-21T00:00:02Z";
    incoming.attributes["feature/sensor_online"] = {
      value: null,
      at: incoming.receivedAt,
      error: "ENODATA",
    };
    const result = reuseTelemetrySignals(previous, incoming);
    expect(result.features).toBe(previous.features);
    expect(result.rawBatch).toBe(previous.rawBatch);
    expect(result.attributes).toBe(incoming.attributes);
    expect(result.revision).toBe("r1");
    expect(result.receivedAt).toBe(incoming.receivedAt);
    expect(previous.attributes["feature/sensor_online"]!.value).toBe("1");
    expect(incoming.features).not.toBe(previous.features);
  });

  it.each([
    [
      "相同长度历史中的修正数值",
      (s: SensorTelemetry) => {
        s.features[0]!.values.temp = 41;
      },
    ],
    [
      "相同数值的新时间戳",
      (s: SensorTelemetry) => {
        s.features[0]!.at = "2026-10-21T00:00:01Z";
      },
    ],
    [
      "删除通道",
      (s: SensorTelemetry) => {
        delete s.features[0]!.values.temp;
      },
    ],
    [
      "缺失数值",
      (s: SensorTelemetry) => {
        s.features[0]!.values.temp = null;
      },
    ],
    [
      "历史清空",
      (s: SensorTelemetry) => {
        s.features = [];
      },
    ],
  ] as const)("%s 不会被缓存掩盖", (_name, change) => {
    const previous = snapshot();
    const incoming = structuredClone(previous);
    change(incoming);
    const result = reuseTelemetrySignals(previous, incoming);
    expect(result.features).toBe(incoming.features);
    expect(result.rawBatch).toBe(previous.rawBatch);
  });

  it.each([
    [
      "同 ID 批次的波形修正",
      (s: SensorTelemetry) => {
        s.rawBatch!.axes.z[1023] = 9;
      },
    ],
    [
      "采样率修正",
      (s: SensorTelemetry) => {
        s.rawBatch!.sampleRate = 2666.7;
      },
    ],
    [
      "批次完成状态",
      (s: SensorTelemetry) => {
        s.rawBatch!.complete = false;
      },
    ],
    [
      "清空原始批次",
      (s: SensorTelemetry) => {
        s.rawBatch = null;
      },
    ],
  ] as const)("%s 会重新计算波形与频谱", (_name, change) => {
    const previous = snapshot();
    const incoming = structuredClone(previous);
    change(incoming);
    const result = reuseTelemetrySignals(previous, incoming);
    expect(result.rawBatch).toBe(incoming.rawBatch);
    expect(result.features).toBe(previous.features);
  });

  it.each([
    "sequenceGaps",
    "crcErrors",
    "bufferDrops",
    "ignoredBytes",
    "drainSequenceGaps",
    "drainCrcErrors",
  ] as const)("迟到的 %s 错误使原批次立即失效", (key) => {
    const previous = snapshot();
    const incoming = structuredClone(previous);
    incoming.rawBatch!.quality[key] = 1;
    const result = reuseTelemetrySignals(previous, incoming);
    expect(validRawBatch(result.rawBatch)).toBe(false);
    expect(validRawBatch(previous.rawBatch)).toBe(true);
  });

  it.each(["sensorId", "model", "source", "revision", "deviceGeneration"] as const)(
    "切换 %s 不复用上一上下文信号",
    (key) => {
      const previous = snapshot();
      const incoming = structuredClone(previous);
      if (key === "sensorId") incoming.sensorId = "sensor-2";
      if (key === "model") incoming.model = "xyz";
      if (key === "source") incoming.source = "mock";
      if (key === "revision") incoming.revision = "r2";
      if (key === "deviceGeneration") incoming.deviceGeneration = "replacement-device";
      expect(reuseTelemetrySignals(previous, incoming)).toBe(incoming);
    },
  );
});
