import { describe, expect, it } from "vitest";
import { validateTelemetry } from "../../src/telemetry/validation";
const fixture = () => ({
  sensorId: "s",
  source: "device",
  model: "xyzs",
  revision: "1",
  receivedAt: new Date().toISOString(),
  mapping: {
    featureDevice: null,
    rawDevice: null,
    featureName: "f",
    rawName: "r",
  },
  attributes: {
    "feature/sensor_online": { value: "1", at: new Date().toISOString() },
  },
  features: [
    {
      at: new Date().toISOString(),
      values: { temperature: null, acceleration: 1 },
    },
  ],
  rawBatch: null,
});
describe("遥测容器边界校验", () => {
  it("接受部分特征缺失与未知扩展，不补零", () => {
    const d = fixture();
    Object.assign(d, { future: "extension" });
    expect(validateTelemetry(d)).toBe(d);
    expect(validateTelemetry(d).features[0]!.values.temperature).toBeNull();
  });
  for (const [name, mutate] of [
    ["缺失映射", (d: any) => delete d.mapping],
    ["损坏特征项", (d: any) => (d.features = [null])],
    ["缺少特征值容器", (d: any) => (d.features[0].values = null)],
    ["错误读回形状", (d: any) => (d.attributes["feature/sensor_online"] = "1")],
    ["伪装型号数组", (d: any) => (d.model = ["xyzs"])],
  ] as const)
    it(`拒绝${name}`, () => {
      const d = fixture();
      mutate(d);
      expect(() => validateTelemetry(d)).toThrow("格式不完整");
    });
});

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
