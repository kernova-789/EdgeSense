import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { createMockTelemetryRuntime } from "../../src/telemetry/mockRuntime";
import { getFeatureDefinitions } from "../../src/telemetry/iio";
import { validRawBatch } from "../../src/telemetry/types";
import type { Sensor } from "../../src/domain";

function fixture(id: string, mode: Sensor["mode"] = "alternating"): Sensor {
  return {
    id,
    port: `RS485-${id}`,
    name: id,
    type: "xyzs",
    machineId: "machine-1",
    point: "驱动端",
    enabled: true,
    baudRate: 115200,
    sampleRate: 5333.4,
    mode,
    address: 1,
    parity: "none",
    online: true,
    monitoring: true,
    phase: "raw",
    temperature: 40,
    rms: 1.4,
    sound: 48,
    rawResult: "normal",
    featureResult: "normal",
    rawAt: "",
    featureAt: "",
    models: {
      raw: {
        source: "generic",
        version: "1.0",
        ready: true,
        sampleRate: 5333.4,
      },
      feature: { source: "generic", version: "1.0", ready: true },
    },
  };
}
function setup(mode: Sensor["mode"] = "alternating") {
  const sensors = [fixture("sensor-1", mode), fixture("sensor-2", mode)];
  const audit: string[] = [];
  const learning = new Set<string>();
  const runtime = createMockTelemetryRuntime({
    sensor: (id) => {
      const found = sensors.find((sensor) => sensor.id === id);
      if (!found) throw new Error("missing");
      return found;
    },
    isLearning: (id) => learning.has(id),
    audit: (message) => audit.push(message),
    changed: () => {},
  });
  const write = (key: string, value: string, id = "sensor-1") =>
    runtime.write(id, {
      key,
      value,
      expectedRevision: runtime.telemetry(id).revision,
    });
  const finish = async (key: string, value: string, id = "sensor-1") => {
    const operation = write(key, value, id);
    await vi.advanceTimersByTimeAsync(601);
    return runtime.operation(id, operation.id);
  };
  return { sensors, runtime, audit, learning, write, finish };
}
beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(new Date("2026-10-20T00:00:00Z"));
});
afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllGlobals();
});

describe("每个传感器的采集缓存和单位", () => {
  it("原始窗口没有可读特征缓存，未开始原始采集时不声称采样率已确认", async () => {
    const { runtime } = setup();
    const initial = runtime.telemetry("sensor-1");
    expect(
      initial.attributes["feature/sensor_sampling_rate_index_available"]?.value,
    ).toBe("0 1 2 3 4 5 6 7 8 9");
    expect(initial.attributes["raw/raw_sampling_frequency"]?.value).toBeNull();
    await vi.advanceTimersByTimeAsync(3100);
    const raw = runtime.telemetry("sensor-1");
    expect(raw.features).toHaveLength(1);
    expect(raw.attributes["feature/sensor_sample_age_ms"]?.value).toBeNull();
    expect(raw.attributes["feature/sensor_sample_age_ms"]?.error).toContain(
      "ENODATA",
    );
    expect(raw.attributes["feature/in_temp_raw"]?.value).toBeNull();
    expect(raw.attributes["raw/raw_sampling_frequency"]?.value).toBe("5333.4");
  });
  it("原始统计按窗口重新计数，批次标识跨窗口仍唯一", async () => {
    const { runtime } = setup();
    runtime.telemetry("sensor-1");
    await vi.advanceTimersByTimeAsync(3100);
    const first = runtime.telemetry("sensor-1");
    await vi.advanceTimersByTimeAsync(1100);
    const second = runtime.telemetry("sensor-1");
    expect(second.attributes["raw/raw_batches"]?.value).toBe("2");
    expect(second.attributes["raw/raw_packets"]?.value).toBe("32");
    await vi.advanceTimersByTimeAsync(2000);
    const feature = runtime.telemetry("sensor-1");
    expect(feature.attributes["raw/raw_batches"]?.value).toBe("2");
    await vi.advanceTimersByTimeAsync(3000);
    const nextWindow = runtime.telemetry("sensor-1");
    expect(nextWindow.attributes["raw/raw_batches"]?.value).toBe("1");
    expect(nextWindow.attributes["raw/raw_packets"]?.value).toBe("16");
    expect(nextWindow.rawBatch!.id).not.toBe(first.rawBatch!.id);
    expect(nextWindow.rawBatch!.id).not.toBe(second.rawBatch!.id);
  });
  it("旧传感器的 g 值转换为原始波形及特征的 m/s²", () => {
    const { runtime, sensors } = setup("raw");
    const raw = runtime.telemetry("sensor-1").rawBatch!;
    const rms = Math.sqrt(
      raw.axes.x.reduce((sum, value) => sum + value * value, 0) /
        raw.axes.x.length,
    );
    expect(rms).toBeGreaterThan(sensors[0]!.rms! * 9.80665 * 0.96);
    expect(rms).toBeLessThan(sensors[0]!.rms! * 9.80665 * 1.05);
    sensors[1]!.mode = "feature";
    expect(
      runtime.telemetry("sensor-2").features[0]!.values.accel_x_rms,
    ).toBeCloseTo(sensors[1]!.rms! * 9.80665, 3);
  });
  it("只在对应窗口更新数据，完整原始批保留自己的采样时间", async () => {
    const { runtime } = setup();
    const initial = runtime.telemetry("sensor-1");
    expect(initial.source).toBe("mock");
    expect(initial.mapping).toEqual({
      featureDevice: null,
      rawDevice: null,
      featureName: "ssf_mems_xyzs",
      rawName: "ssf_mems_xyzs_raw",
    });
    expect(initial.features).toHaveLength(1);
    expect(initial.rawBatch).toBeNull();
    expect(Object.keys(initial.features[0]!.values)).toHaveLength(29);
    expect(initial.features[0]!.values.temp).toBeGreaterThan(39);
    expect(initial.features[0]!.values.count6_startup_flags).toBe(7);
    await vi.advanceTimersByTimeAsync(3100);
    const raw = runtime.telemetry("sensor-1");
    expect(raw.features).toEqual(initial.features);
    expect(validRawBatch(raw.rawBatch)).toBe(true);
    expect(raw.rawBatch?.axes.y).toHaveLength(1024);
    expect(raw.rawBatch?.axes.z).toHaveLength(1024);
    await vi.advanceTimersByTimeAsync(3000);
    const features = runtime.telemetry("sensor-1");
    expect(features.features).toHaveLength(2);
    expect(features.rawBatch).toEqual(raw.rawBatch);
    expect(features.revision).toBe(initial.revision);
  });
  it("两个传感器不会共享缓存，停用后不继续展示历史数据", async () => {
    const { runtime, sensors } = setup("raw");
    const first = runtime.telemetry("sensor-1");
    const other = runtime.telemetry("sensor-2");
    expect(first.rawBatch?.id).not.toBe(other.rawBatch?.id);
    expect(first.rawBatch?.axes.x).not.toEqual(other.rawBatch?.axes.x);
    expect(first.features).toEqual([]);
    first.rawBatch!.axes.x[0] = 100000;
    expect(runtime.telemetry("sensor-1").rawBatch!.axes.x[0]).not.toBe(100000);
    sensors[0]!.online = false;
    const offline = runtime.telemetry("sensor-1");
    expect(offline.rawBatch).toBeNull();
    expect(offline.features).toEqual([]);
    expect(runtime.telemetry("sensor-2").rawBatch).toEqual(other.rawBatch);
    expect(offline.attributes["feature/sensor_online"]?.value).toBe("0");
  });
  it("特征模式没有原始数据，历史记录有上限且单位从元数据取得", async () => {
    const { runtime } = setup("feature");
    for (let index = 0; index < 126; index++) {
      runtime.telemetry("sensor-1");
      await vi.advanceTimersByTimeAsync(1100);
    }
    const telemetry = runtime.telemetry("sensor-1");
    expect(telemetry.features).toHaveLength(120);
    expect(telemetry.rawBatch).toBeNull();
    for (const field of getFeatureDefinitions("xyzs"))
      expect(telemetry.features.at(-1)!.values[field.key]).toBeTypeOf("number");
    expect(telemetry.attributes["feature/in_velocity_x_rms_scale"]?.value).toBe(
      "0.00001",
    );
    expect(
      telemetry.attributes["feature/sensor_firmware_version"]?.value,
    ).toBeNull();
  });
});

describe("异步 IIO 配置与并发约束", () => {
  it("IIO 模式写入也遵守奇偶校验只支持特征采集的驱动约束", async () => {
    const { sensors, write, finish } = setup("feature");
    sensors[0]!.parity = "even";
    expect(() => write("feature/sensor_acquisition_mode", "raw")).toThrow(
      "奇偶校验",
    );
    expect(() =>
      write("feature/sensor_acquisition_mode", "alternating"),
    ).toThrow("奇偶校验");
    expect(sensors[0]!.mode).toBe("feature");
    const operation = await finish(
      "feature/sensor_acquisition_mode",
      "feature",
    );
    expect(operation.state).toBe("succeeded");
  });
  it("关闭原始 buffer 后后台诊断不再刷新正常结果，学习与监测也会拒绝缺失输入", async () => {
    vi.stubGlobal("window", { setInterval, clearInterval });
    const { mockApi } = await import("../../src/api/mock");
    await mockApi.resetDemo();
    const stop = mockApi.subscribe(
      () => {},
      (error) => {
        throw error;
      },
    );
    try {
      const reading = mockApi.telemetry("sensor-1");
      await vi.advanceTimersByTimeAsync(40);
      const telemetry = await reading;
      const writing = mockApi.writeIio("sensor-1", {
        key: "raw/buffer/enable",
        value: "0",
        expectedRevision: telemetry.revision,
      });
      await vi.advanceTimersByTimeAsync(40);
      await writing;
      await vi.advanceTimersByTimeAsync(5000);
      const readingSnapshot = mockApi.snapshot();
      await vi.advanceTimersByTimeAsync(150);
      const source = (await readingSnapshot).sensors.find(
        (sensor) => sensor.id === "sensor-1",
      )!;
      expect(source.rawResult).toBe("unknown");
      expect(source.rawAt).toBe("");
      expect(source.monitoring).toBe(false);
      await expect(
        mockApi.startLearning(source.id, source.mode),
      ).rejects.toThrow("采集输入");
      await expect(mockApi.setMonitoring(source.id, true)).rejects.toThrow(
        "采集输入",
      );
    } finally {
      stop();
      await mockApi.resetDemo();
    }
  });
  it("特征掩码或扫描布局改变会暂停旧诊断，完整输入恢复也不自动恢复监测", async () => {
    const { sensors, runtime, finish } = setup();
    sensors[0]!.rawAt = new Date().toISOString();
    sensors[0]!.featureAt = new Date().toISOString();
    await finish("feature/sensor_feature_enable", "31");
    expect(runtime.acquisitionAvailable("sensor-1", "feature")).toBe(false);
    expect(runtime.acquisitionAvailable("sensor-1", "raw")).toBe(true);
    expect(sensors[0]!.monitoring).toBe(false);
    expect(sensors[0]!.featureResult).toBe("unknown");
    expect(sensors[0]!.featureAt).toBe("");
    await finish("feature/sensor_feature_enable", "63");
    expect(runtime.acquisitionAvailable("sensor-1", "feature")).toBe(true);
    expect(sensors[0]!.monitoring).toBe(false);
    await finish("raw/buffer/enable", "0");
    await finish("raw/scan_elements/in_count0_packet_sequence_en", "0");
    await finish("raw/buffer/enable", "1");
    expect(runtime.acquisitionAvailable("sensor-1", "raw")).toBe(false);
    expect(sensors[0]!.rawAt).toBe("");
  });
  it("返回运行任务，完成后才提交；采样率变化保留旧模型并停止不兼容监测", async () => {
    const { runtime, sensors, write, audit } = setup();
    const original = runtime.telemetry("sensor-1");
    const operation = write("feature/sensor_sampling_rate_index", "0");
    expect(operation.state).toBe("running");
    expect(sensors[0]!.sampleRate).toBe(5333.4);
    expect(runtime.telemetry("sensor-1").revision).toBe(original.revision);
    await vi.advanceTimersByTimeAsync(601);
    const completed = runtime.operation("sensor-1", operation.id);
    expect(completed.state).toBe("succeeded");
    expect(sensors[0]!.sampleRate).toBe(533.34);
    expect(sensors[0]!.models.raw.sampleRate).toBe(5333.4);
    expect(sensors[0]!.monitoring).toBe(false);
    expect(completed.result?.revision).not.toBe(original.revision);
    expect(audit.some((line) => line.includes("配置成功"))).toBe(true);
  });
  it("每传感器独立锁，拒绝过期版本和跨传感器读取任务", async () => {
    const { runtime, write, sensors } = setup();
    const operation = write("feature/sensor_baudrate", "9600");
    expect(() => write("feature/sensor_baudrate", "19200")).toThrow("正在执行");
    const second = write("feature/sensor_baudrate", "19200", "sensor-2");
    expect(second.state).toBe("running");
    expect(() => runtime.operation("sensor-2", operation.id)).toThrow("找不到");
    await vi.advanceTimersByTimeAsync(601);
    expect(sensors[0]!.baudRate).toBe(9600);
    expect(sensors[1]!.baudRate).toBe(19200);
    expect(() =>
      runtime.write("sensor-1", {
        key: "feature/sensor_baudrate",
        value: "115200",
        expectedRevision: "old",
      }),
    ).toThrow("配置版本");
  });
  it("只允许已知可写属性，阻止固件路径、学习中写入与中途状态变化", async () => {
    const { runtime, learning, write, sensors } = setup();
    expect(() => write("feature/sensor_online", "1")).toThrow("只读");
    expect(() => write("feature/../../etc/passwd", "1")).toThrow("允许列表");
    expect(() =>
      write("feature/sensor_firmware_update", "compatible.bin"),
    ).toThrow("可信固件");
    expect(() => write("feature/sensor_feature_enable", "64")).toThrow("63");
    learning.add("sensor-1");
    expect(() => write("feature/sensor_baudrate", "9600")).toThrow("正在学习");
    learning.clear();
    const operation = write("feature/sensor_baudrate", "9600");
    sensors[0]!.sampleRate = 26667;
    await vi.advanceTimersByTimeAsync(601);
    expect(runtime.operation("sensor-1", operation.id).state).toBe("failed");
    expect(sensors[0]!.baudRate).toBe(115200);
    expect(() => runtime.assertUnlocked("sensor-1")).not.toThrow();
  });
  it("必须先关 buffer 才改扫描，扫描修改不会自行重启 buffer", async () => {
    const { runtime, write, finish } = setup("raw");
    expect(runtime.telemetry("sensor-1").rawBatch).not.toBeNull();
    expect(() => write("raw/scan_elements/in_accel_x_en", "0")).toThrow(
      "先关闭",
    );
    await finish("raw/buffer/enable", "0");
    expect(runtime.telemetry("sensor-1").rawBatch).toBeNull();
    await finish("raw/scan_elements/in_accel_x_en", "0");
    const disabled = runtime.telemetry("sensor-1");
    expect(disabled.attributes["raw/buffer/enable"]?.value).toBe("0");
    expect(disabled.rawBatch).toBeNull();
    await finish("raw/buffer/enable", "1");
    expect(runtime.telemetry("sensor-1").rawBatch).toBeNull();
    expect(runtime.telemetry("sensor-2").rawBatch).not.toBeNull();
  });
  it("旧配置入口使已有 telemetry 版本失效；模式写入同步旧 Sensor", async () => {
    const { runtime, sensors, write, finish } = setup("raw");
    const before = runtime.telemetry("sensor-1");
    sensors[0]!.baudRate = 57600;
    runtime.invalidate("sensor-1");
    const after = runtime.telemetry("sensor-1");
    expect(after.revision).not.toBe(before.revision);
    expect(after.attributes["feature/sensor_baudrate"]?.value).toBe("57600");
    const operation = await finish(
      "feature/sensor_acquisition_mode",
      "feature",
    );
    expect(operation.state).toBe("succeeded");
    expect(sensors[0]!.mode).toBe("feature");
    expect(runtime.telemetry("sensor-1").rawBatch).toBeNull();
    expect(() => write("feature/sensor_poll_min_interval_ms", "4000")).toThrow(
      "不能大于",
    );
  });
  it("只有型号元数据并不代表当前产品已开放该型号配置", () => {
    const { sensors, write, runtime } = setup();
    sensors[0]!.type = "xyz";
    expect(runtime.telemetry("sensor-1").model).toBe("xyz");
    expect(() => write("feature/sensor_baudrate", "9600")).toThrow("尚未启用");
    sensors[0]!.type = "";
    expect(() => runtime.telemetry("sensor-1")).toThrow("尚未配置");
  });
  it("改变交替窗口时长会从特征重开，扫描改动会丢弃旧布局历史", async () => {
    const { runtime, finish, sensors } = setup();
    runtime.telemetry("sensor-1");
    await vi.advanceTimersByTimeAsync(3100);
    expect(runtime.phase("sensor-1")).toBe("raw");
    await finish("feature/sensor_raw_duration_ms", "5000");
    expect(sensors[0]!.phase).toBe("feature");
    await finish("feature/buffer/enable", "0");
    expect(runtime.telemetry("sensor-1").features).toEqual([]);
    await finish("feature/scan_elements/in_temp_en", "0");
    await finish("feature/buffer/enable", "1");
    await vi.advanceTimersByTimeAsync(1001);
    const after = runtime.telemetry("sensor-1");
    expect(after.features.length).toBeGreaterThan(0);
    expect(after.features.every((sample) => sample.values.temp === null)).toBe(
      true,
    );
  });
});
