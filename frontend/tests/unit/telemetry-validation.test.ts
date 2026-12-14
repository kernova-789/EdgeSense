import { describe, expect, it } from "vitest";
import { validateTelemetry } from "../../src/telemetry/validation";

const fixture = () => ({
  sensorId: "s",
  name: "测试传感器",
  port: "RS485-1",
  source: "device",
  model: "xyzs",
  online: true,
  revision: "1",
  receivedAt: new Date().toISOString(),
  validForMs: 15000,
  baudRate: 128000,
  sampleRate: 5333.4,
  error: null,
  controlAttributeError: null,
  configurationBusy: false,
  acquisition: null,
  featureMeta: { at: new Date().toISOString(), sampleAgeMs: 100, fresh: true, busy: false },
  mapping: {
    featureDevice: null,
    rawDevice: null,
    soundDevice: null,
    featureName: "f",
    rawName: "r",
    soundName: "s",
  },
  attributes: {
    "feature/sensor_online": { value: "1", at: new Date().toISOString() },
  },
  attributeCapabilities: {},
  configuration: null,
  latestValues: {},
  features: [
    {
      at: new Date().toISOString(),
      values: { temperature: null, acceleration: 1 },
    },
  ],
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
  rawBatch: null,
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
});

describe("遥测容器边界校验", () => {
  it("接受部分特征缺失与未知扩展，不补零", () => {
    const d = fixture();
    Object.assign(d, { future: "extension" });
    expect(validateTelemetry(d)).toBe(d);
    expect(validateTelemetry(d).features[0]!.values.temperature).toBeNull();
  });

  for (const [name, mutate] of [
    ["缺失映射", (d: Record<string, unknown>) => delete d.mapping],
    ["损坏特征项", (d: Record<string, unknown>) => (d.features = [null])],
    [
      "缺少特征值容器",
      (d: Record<string, unknown>) => ((d.features as Array<Record<string, unknown>>)[0]!.values = null),
    ],
    [
      "错误读回形状",
      (d: Record<string, unknown>) =>
        ((d.attributes as Record<string, unknown>)["feature/sensor_online"] = "1"),
    ],
    ["伪装型号数组", (d: Record<string, unknown>) => (d.model = ["xyzs"])],
  ] as const) {
    it(`拒绝${name}`, () => {
      const d = fixture() as unknown as Record<string, unknown>;
      mutate(d);
      expect(() => validateTelemetry(d)).toThrow("格式不完整");
    });
  }

  it("限制进入绘图缓存的历史长度，保留最新120个样本", () => {
    const d = fixture();
    d.features = Array.from({ length: 160 }, (_, i) => ({
      at: new Date(Date.now() + i).toISOString(),
      values: { temperature: null, acceleration: i },
    }));
    const v = validateTelemetry(d);
    expect(v.features).toHaveLength(120);
    expect(v.features[0]!.values.acceleration).toBe(40);
    expect(d.features).toHaveLength(160);
  });
});
