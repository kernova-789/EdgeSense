import { describe, expect, it, vi } from "vitest";
import {
  guardDeviceApi,
  iioWriteReason,
  serviceActionReason,
  validDeviceCapabilities,
  type ServiceCapabilities,
} from "../../src/capabilities";
import { validateTelemetry } from "../../src/telemetry/validation";
import type { EdgeApi } from "../../src/api/types";
import type { SensorTelemetry } from "../../src/telemetry/types";

const readOnly: ServiceCapabilities = {
  readOnly: true, configuration: false, learning: false, history: false,
  remoteSupport: false, iioWrite: false, soundCapture: false,
  rawCapture: false, firmwareUpdate: false, monitoring: false,
};
const unavailable = { supported: true, available: false, reason: "service_not_implemented" };
function telemetry(): SensorTelemetry {
  return {
    sensorId: "sensor-1", source: "device", model: "xyzs", revision: "r1",
    receivedAt: "2026-10-30T00:00:00Z",
    mapping: { featureDevice: "feature", rawDevice: "raw", soundDevice: "sound",
      featureName: "ssf_mems_xyzs", rawName: "ssf_mems_xyzs_raw", soundName: "ssf_mems_xyzs_sound" },
    attributes: {}, features: [], rawBatch: null,
    serviceCapabilities: readOnly,
    deviceCapabilities: { configuration: unavailable, rawCapture: unavailable,
      soundCapture: unavailable, firmwareUpdate: unavailable, featureHistory: unavailable },
    attributeCapabilities: { "feature/sensor_sound_capture": { supported: true, present: true,
      access: "write", readPolicy: "never", required: false, reason: "" } },
    soundStatus: { active: false, packets: 0, sequenceGaps: 0, crcErrors: 0,
      ignoredBytes: 0, bufferDrops: 0, captures: 0, error: 0 },
    latestValues: { temp: { raw: 250, scale: 0.1, offset: 0, iioValue: 25,
      iioUnit: "°C", value: 25, unit: "°C", at: "2026-10-30T00:00:00Z" } },
  };
}

describe("真实服务能力门控", () => {
  it("缺少能力时关闭操作入口，演示数据继续可操作", () => {
    expect(serviceActionReason(undefined, "learning")).not.toBe("");
    expect(serviceActionReason(readOnly, "learning")).toContain("仅开放读取");
    expect(serviceActionReason(undefined, "learning", true)).toBe("");
    expect(serviceActionReason({ ...readOnly, readOnly: false }, "iioWrite")).not.toBe("");
  });
  it("有入口、型号支持也不能绕过服务能力；不支持型号单独说明", () => {
    const data = telemetry();
    expect(iioWriteReason(data, "feature/sensor_sound_capture")).toContain("仅开放读取");
    data.deviceCapabilities!.soundCapture = { supported: false, available: false, reason: "model_not_supported" };
    expect(iioWriteReason(data, "feature/sensor_sound_capture")).toContain("型号不支持");
    data.source = "mock";
    expect(iioWriteReason(data, "feature/sensor_sound_capture")).toBe("");
  });
  it("在发送请求前拦截所有未开放操作，读接口保持可用，能力变化立即生效", async () => {
    const methods = ["saveSensor", "testConnection", "writeIio", "setMonitoring", "startLearning", "cancelLearning",
      "selectModel", "saveMachine", "saveTask", "acknowledgeAlarm", "resetDemo", "deviceIdentity", "currentSupport",
      "submitSupport", "supportTicket", "decideRemote", "stopSupport"] as const;
    const transport = Object.fromEntries([...methods, "snapshot", "telemetry", "iioOperation", "subscribe"]
      .map(name => [name, vi.fn().mockResolvedValue("ok")])) as unknown as EdgeApi;
    let capabilities = readOnly;
    const guarded = guardDeviceApi(transport, () => capabilities);
    for (const method of methods) {
      // Deliberately invoke the programmatic entry with stale/irrelevant arguments.
      await expect((guarded[method] as (...args: any[]) => Promise<unknown>)("sensor-1", { key: "feature/sensor_sound_capture" }))
        .rejects.toThrow();
      expect(transport[method]).not.toHaveBeenCalled();
    }
    await expect(guarded.snapshot()).resolves.toBe("ok");
    await expect(guarded.telemetry("sensor-1")).resolves.toBe("ok");
    capabilities = { ...readOnly, readOnly: false, learning: true };
    await expect(guarded.cancelLearning("job-1")).resolves.toBe("ok");
    capabilities = readOnly;
    await expect(guarded.cancelLearning("job-1")).rejects.toThrow();
    expect(transport.cancelLearning).toHaveBeenCalledTimes(1);
  });
});

describe("阶段 1 只读遥测边界", () => {
  it("接受零数据声音状态和当前单值，并且不把当前值填进趋势历史", () => {
    const data = validateTelemetry(telemetry());
    expect(data.soundStatus?.captures).toBe(0);
    expect(data.latestValues?.temp?.value).toBe(25);
    expect(data.features).toEqual([]);
  });
  it.each([
    (data: any) => { data.soundStatus.packets = -1; },
    (data: any) => { data.soundStatus.error = 1; },
    (data: any) => { data.soundStatus.captures = 4294967296; },
    (data: any) => { data.attributeCapabilities["feature/sensor_sound_capture"].readPolicy = "sometimes"; },
    (data: any) => { data.latestValues.temp.value = Infinity; },
    (data: any) => { data.serviceCapabilities.iioWrite = "false"; },
  ])("拒绝损坏的新增字段", mutate => {
    const data = telemetry(); mutate(data);
    expect(() => validateTelemetry(data)).toThrow("格式不完整");
  });
  it("拒绝宣称不支持但可用的设备能力", () => {
    expect(validDeviceCapabilities({ ...telemetry().deviceCapabilities,
      soundCapture: { supported: false, available: true, reason: "" } })).toBe(false);
  });
});
