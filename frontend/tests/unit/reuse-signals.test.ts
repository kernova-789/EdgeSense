import { describe, expect, it } from "vitest";
import {
  accumulateFeatureHistory,
  reuseTelemetrySignals,
} from "../../src/telemetry/reuseSignals";
import { validRawBatch, type SensorTelemetry } from "../../src/telemetry/types";

function makeTelemetry(overrides: Partial<SensorTelemetry> = {}): SensorTelemetry {
  return {
    sensorId: "sensor-1",
    name: "测试传感器",
    port: "RS485-1",
    source: "device",
    model: "xyzs",
    online: true,
    revision: "r1",
    receivedAt: "2026-10-21T00:00:01Z",
    validForMs: 15000,
    deviceGeneration: "gen-1",
    baudRate: 128000,
    sampleRate: 5333.4,
    error: null,
    controlAttributeError: null,
    configurationBusy: false,
    acquisition: null,
    featureMeta: {
      at: "2026-10-21T00:00:00Z",
      sampleAgeMs: 100,
      fresh: true,
      busy: false,
    },
    mapping: {
      parent: "/sys/devices/platform/serial0/serial0-0",
      featureDevice: "iio:device1",
      rawDevice: "iio:device2",
      soundDevice: "iio:device3",
      featureName: "ssf_mems_xyzs",
      rawName: "ssf_mems_xyzs_raw",
      soundName: "ssf_mems_xyzs_sound",
    },
    attributes: {
      "feature/sensor_online": { value: "1", at: "2026-10-21T00:00:01Z" },
    },
    attributeCapabilities: {},
    configuration: null,
    latestValues: {
      temp: {
        raw: 4000,
        scale: 0.01,
        offset: 0,
        iioValue: 40,
        iioUnit: "°C",
        value: 40,
        unit: "°C",
        at: "2026-10-21T00:00:00Z",
      },
      accel_x_rms: {
        raw: 13,
        scale: 0.0980665,
        offset: 0,
        iioValue: 1.25,
        iioUnit: "m/s²",
        value: 1.25,
        unit: "m/s²",
        at: "2026-10-21T00:00:00Z",
      },
    },
    features: [{ at: "2026-10-21T00:00:00Z", values: { temp: 40, accel_x_rms: 1.25 } }],
    rawInfo: {
      supported: true,
      status: null,
      manualStatus: null,
      busy: false,
      streaming: false,
      streamError: null,
      waitingCleanup: false,
      cleanupRequired: false,
      history: null,
    },
    soundInfo: {
      supported: true,
      status: null,
      manualStatus: null,
      busy: false,
      streaming: false,
      streamError: null,
      waitingCleanup: false,
      cleanupRequired: false,
      history: null,
    },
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
    soundBatch: null,
    serviceCapabilities: {
      readOnly: false,
      featureObservation: true,
      featureCapture: true,
      rawCapture: true,
      soundCapture: true,
      configuration: true,
      historyStorage: true,
      firmwareUpdate: false,
    },
    deviceCapabilities: {
      featureObservation: { supported: true, available: true, reason: "" },
      featureCapture: { supported: true, available: true, reason: "" },
      rawCapture: { supported: true, available: true, reason: "" },
      soundCapture: { supported: true, available: true, reason: "" },
      configuration: { supported: true, available: true, reason: "" },
      firmwareUpdate: { supported: false, available: false, reason: "" },
    },
    ...overrides,
  };
}

describe("重复遥测响应复用曲线输入与实时特征滚动累积", () => {
  it("重复 JSON 不重建信号，但最新状态、错误与读回时间仍生效", () => {
    const previous = makeTelemetry();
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
    expect(result.receivedAt).toBe(incoming.receivedAt);
  });

  it("实机模式（features 为空数组）时从 latestValues 自动累积滚动特征历史", () => {
    const t1 = makeTelemetry({
      features: [],
      featureMeta: { at: "2026-10-21T00:00:01Z", sampleAgeMs: 100, fresh: true, busy: false },
    });
    const first = reuseTelemetrySignals(null, t1);
    expect(first.features).toHaveLength(1);
    expect(first.features[0]!.values.temp).toBe(40);

    // 相同时间戳和相同数值时复用引用、不重复追加
    const dup = reuseTelemetrySignals(first, structuredClone(t1));
    expect(dup.features).toBe(first.features);

    // 新时间戳推进时追加到滚动历史
    const t2 = makeTelemetry({
      features: [],
      featureMeta: { at: "2026-10-21T00:00:02Z", sampleAgeMs: 90, fresh: true, busy: false },
    });
    t2.latestValues.temp!.value = 41.2;
    const second = reuseTelemetrySignals(dup, t2);
    expect(second.features).toHaveLength(2);
    expect(second.features[1]!.values.temp).toBe(41.2);
  });

  it("滚动历史超出上限时自动裁剪为最新 maxSamples 点", () => {
    let history = accumulateFeatureHistory([], makeTelemetry({ features: [] }), 5);
    for (let i = 1; i <= 8; i += 1) {
      const sample = makeTelemetry({
        features: [],
        featureMeta: {
          at: new Date(Date.parse("2026-10-21T00:00:00Z") + i * 1000).toISOString(),
          sampleAgeMs: 100,
          fresh: true,
          busy: false,
        },
      });
      sample.latestValues.temp!.value = 30 + i;
      history = accumulateFeatureHistory(history, sample, 5);
    }
    expect(history).toHaveLength(5);
    expect(history[0]!.values.temp).toBe(34);
    expect(history[4]!.values.temp).toBe(38);
  });

  it.each([
    "sequenceGaps",
    "crcErrors",
    "bufferDrops",
    "ignoredBytes",
    "drainSequenceGaps",
    "drainCrcErrors",
  ] as const)("迟到的 %s 错误使原批次立即失效", (key) => {
    const previous = makeTelemetry();
    const incoming = structuredClone(previous);
    incoming.rawBatch!.quality[key] = 1;
    const result = reuseTelemetrySignals(previous, incoming);
    expect(validRawBatch(result.rawBatch)).toBe(false);
    expect(validRawBatch(previous.rawBatch)).toBe(true);
  });

  it.each(["sensorId", "model", "source", "revision", "deviceGeneration"] as const)(
    "切换 %s 不复用上一上下文信号",
    (key) => {
      const previous = makeTelemetry();
      const incoming = structuredClone(previous);
      if (key === "sensorId") incoming.sensorId = "sensor-2";
      if (key === "model") incoming.model = "xyz";
      if (key === "source") incoming.source = "mock";
      if (key === "revision") incoming.revision = "r2";
      if (key === "deviceGeneration") incoming.deviceGeneration = "replacement-device";
      const result = reuseTelemetrySignals(previous, incoming);
      expect(result.rawBatch).toBe(incoming.rawBatch);
      expect(result.features).not.toBe(previous.features);
    },
  );
});
