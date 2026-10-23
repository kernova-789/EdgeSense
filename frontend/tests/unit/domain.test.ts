import { describe, expect, it } from "vitest";
import {
  canMonitor,
  isModelCompatible,
  machineHealth,
  routes,
  sensorConfig,
  sensorHealth,
  validateConfig,
} from "../../src/domain";
import type { Sensor } from "../../src/domain";

function sensor(): Sensor {
  const at = new Date().toISOString();
  return {
    id: "sensor-1",
    port: "RS485-1",
    name: "轴承",
    type: "xyzs",
    machineId: "machine-1",
    point: "驱动端",
    enabled: true,
    baudRate: 115200,
    sampleRate: 5333.4,
    mode: "alternating",
    address: 1,
    parity: "none",
    online: true,
    monitoring: true,
    phase: "raw",
    temperature: 40,
    rms: 1.2,
    sound: 0.5,
    rawResult: "normal",
    featureResult: "normal",
    rawAt: at,
    featureAt: at,
    models: {
      raw: { source: "generic", version: "1", ready: true, sampleRate: 5333.4 },
      feature: { source: "generic", version: "1", ready: true },
    },
  };
}
describe("采集与模型的约束", () => {
  it("双模式包含两条独立路线", () => {
    expect(routes("alternating")).toEqual(["raw", "feature"]);
    expect(routes("feature")).toEqual(["feature"]);
  });
  it("拒绝未选择或尚未支持的型号", () => {
    const config = sensorConfig(sensor());
    config.type = "";
    expect(validateConfig(config)).toMatch("型号");
    config.type = "xyz";
    expect(validateConfig(config)).toMatch("型号");
  });
  it("拒绝不支持的速率和非法地址", () => {
    const config = sensorConfig(sensor());
    config.baudRate = 12345;
    expect(validateConfig(config)).toMatch("波特率");
    config.baudRate = 115200;
    config.sampleRate = 123;
    expect(validateConfig(config)).toMatch("采样率");
    config.sampleRate = 5333.4;
    config.address = 0;
    expect(validateConfig(config)).toMatch("地址");
  });
  it("采样率变化使原始振动模型不兼容", () => {
    const s = sensor();
    s.sampleRate = 26667;
    expect(isModelCompatible(s, "raw")).toBe(false);
    expect(canMonitor(s)).toBe(false);
  });
  it("特征模式不要求原始振动模型就绪", () => {
    const s = sensor();
    s.mode = "feature";
    s.models.raw.ready = false;
    expect(canMonitor(s)).toBe(true);
  });
  it("双模式必须有两个可用模型", () => {
    const s = sensor();
    s.models.feature.ready = false;
    expect(canMonitor(s)).toBe(false);
  });
});
describe("诊断新鲜度与机器状态", () => {
  it("后端连接中断时不沿用正常状态", () => {
    expect(sensorHealth(sensor(), Date.now(), false)).toBe("unknown");
  });
  it("两条路线都正常且数据有效才返回正常", () =>
    expect(sensorHealth(sensor())).toBe("normal"));
  it("任何有效路线告警会使双模式告警", () => {
    const s = sensor();
    s.featureResult = "warning";
    expect(sensorHealth(s)).toBe("warning");
  });
  it("过期的正常结果不能当作当前正常", () => {
    const s = sensor();
    s.featureAt = new Date(Date.now() - 16000).toISOString();
    expect(sensorHealth(s)).toBe("unknown");
  });
  it("过期告警保留在历史但不当作当前结果", () => {
    const s = sensor();
    s.featureResult = "warning";
    s.featureAt = new Date(Date.now() - 16000).toISOString();
    expect(sensorHealth(s)).toBe("unknown");
  });
  it("离线、暂停都无法产生正常状态", () => {
    const s = sensor();
    s.online = false;
    expect(sensorHealth(s)).toBe("unknown");
    s.online = true;
    s.monitoring = false;
    expect(sensorHealth(s)).toBe("unknown");
  });
  it("机器的缺失测点不能被汇总为正常", () => {
    const s = sensor();
    s.rawAt = "";
    expect(
      machineHealth(
        { id: "machine-1", name: "水泵", kind: "水泵", location: "" },
        [s],
      ),
    ).toBe("unknown");
  });
});
