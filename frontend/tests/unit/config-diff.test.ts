import { describe, expect, it } from "vitest";
import {
  buildSettingsMap,
  diffConfiguration,
  draftFromConfiguration,
  validateConfigDraft,
} from "../../src/telemetry/configDiff";
import { mockClient } from "../../src/api/mock";
import type { StructuredConfiguration } from "../../src/telemetry/types";

function sampleConfig(): StructuredConfiguration {
  return {
    schedule: {
      mode: "alternating",
      availableModes: ["alternating", "feature", "raw", "sound", "off"],
      durationRangeMs: { min: 1000, max: 600_000 },
      routes: {
        feature: { supported: true, alternatingEnabled: true, durationMs: 5000 },
        raw: { supported: true, alternatingEnabled: true, durationMs: 5000 },
        sound: { supported: true, alternatingEnabled: false, durationMs: 5000 },
      },
      rawBatchSamples: 1024,
      availableRawBatchSamples: [1024, 2048, 4096, 8192],
    },
    poll: {
      mode: "fixed",
      availableModes: ["fixed", "adaptive"],
      effectiveIntervalMs: 1000,
      fixedIntervalMs: 1000,
      minIntervalMs: 500,
      maxIntervalMs: 5000,
      intervalRangeMs: { min: 100, max: 60_000 },
    },
    sensor: {
      baudrate: 128000,
      availableBaudrates: [115200, 128000, 256000],
      samplingRateIndex: 6,
      samplingFrequencyHz: 5333.4,
      availableSamplingRates: [
        { index: 5, frequencyHz: 2963 },
        { index: 6, frequencyHz: 5333.4 },
      ],
      samplingLengthIndex: 0,
      availableSamplingLengths: [
        { index: 0, samples: 2048 },
        { index: 1, samples: 4096 },
      ],
      featureEnable: {
        supported: true,
        mask: 63,
        range: { min: 0, max: 63 },
        flags: {
          accelXHighFreqRms: true,
          accelYHighFreqRms: true,
          accelZHighFreqRms: true,
          velocityXLowFreqRms: true,
          velocityYLowFreqRms: true,
          velocityZLowFreqRms: true,
        },
      },
      parameterSwitch: "0",
      firmwareVersion: 204,
    },
    clocks: {
      availableClocks: ["realtime", "monotonic", "boottime"],
      feature: "realtime",
      raw: "realtime",
      sound: "realtime",
    },
  };
}

describe("结构化配置 Diff 与复合 settings 生成", () => {
  it("未修改时返回空变更列表", () => {
    const cfg = sampleConfig();
    const draft = draftFromConfiguration(cfg);
    expect(validateConfigDraft(draft, cfg, "xyzs")).toBeNull();
    expect(diffConfiguration(draft, cfg, "xyzs")).toEqual([]);
  });

  it("多字段修改精确生成后端复合 settings 键值并标记串口与流重启风险", () => {
    const cfg = sampleConfig();
    const draft = draftFromConfiguration(cfg);
    draft.mode = "feature";
    draft.altSound = true;
    draft.featureEnableMask = 63 ^ 32; // 关闭 bit5 (accelXHighFreqRms) -> 31
    draft.baudrate = 256000;
    draft.clockRaw = "monotonic";

    expect(validateConfigDraft(draft, cfg, "xyzs")).toBeNull();
    const changes = diffConfiguration(draft, cfg, "xyzs");
    const settings = buildSettingsMap(changes);
    expect(settings).toEqual({
      "feature/sensor_acquisition_mode": "feature",
      "feature/sensor_alternating_sound_en": "1",
      "feature/sensor_feature_enable": "31",
      "feature/sensor_baudrate": "256000",
      "raw/current_timestamp_clock": "monotonic",
    });
    expect(changes.find((c) => c.key === "feature/sensor_baudrate")?.affectsSerial).toBe(true);
    expect(changes.find((c) => c.key === "raw/current_timestamp_clock")?.pausesStream).toBe(true);
  });

  it("拒绝全部关闭交替路线以及 min > max 轮询周期", () => {
    const cfg = sampleConfig();
    const draft = draftFromConfiguration(cfg);
    draft.altFeature = false;
    draft.altRaw = false;
    draft.altSound = false;
    expect(validateConfigDraft(draft, cfg, "xyzs")).toContain("至少须保留一条启用路线");

    draft.altFeature = true;
    draft.pollMinMs = 8000;
    draft.pollMaxMs = 5000;
    expect(validateConfigDraft(draft, cfg, "xyzs")).toContain("自适应最短周期不能大于最长周期");
  });

  it("19 项设置按原有顺序生成，且只标记 4 个串口参数和 2 个波形时钟", async () => {
    const cfg = sampleConfig();
    const draft = {
      mode: "raw", altFeature: false, altRaw: false, altSound: true,
      featureDurationMs: 1000, rawDurationMs: 2000, soundDurationMs: 3000,
      rawBatchSamples: 4096, pollMode: "adaptive", pollFixedMs: 1200,
      pollMinMs: 300, pollMaxMs: 6000, baudrate: 256000, samplingRateIndex: 5,
      samplingLengthIndex: 1, featureEnableMask: 21,
      clockFeature: "monotonic", clockRaw: "boottime", clockSound: "monotonic",
    };
    const changes = diffConfiguration(draft, cfg, "xyzs");
    const expected = {
      "feature/sensor_acquisition_mode": "raw",
      "feature/sensor_alternating_feature_en": "0",
      "feature/sensor_alternating_raw_en": "0",
      "feature/sensor_alternating_sound_en": "1",
      "feature/sensor_feature_duration_ms": "1000",
      "feature/sensor_raw_duration_ms": "2000",
      "feature/sensor_sound_duration_ms": "3000",
      "feature/sensor_raw_batch_samples": "4096",
      "feature/sensor_poll_mode": "adaptive",
      "feature/sensor_poll_fixed_interval_ms": "1200",
      "feature/sensor_poll_min_interval_ms": "300",
      "feature/sensor_poll_max_interval_ms": "6000",
      "feature/sensor_baudrate": "256000",
      "feature/sensor_sampling_rate_index": "5",
      "feature/sensor_sampling_length_index": "1",
      "feature/sensor_feature_enable": "21",
      "feature/current_timestamp_clock": "monotonic",
      "raw/current_timestamp_clock": "boottime",
      "sound/current_timestamp_clock": "monotonic",
    };
    const settings = buildSettingsMap(changes);
    expect(settings).toEqual(expected);
    expect(changes.map((c) => c.key)).toEqual(Object.keys(expected));
    expect(changes.filter((c) => c.affectsSerial).map((c) => c.key)).toEqual([
      "feature/sensor_baudrate", "feature/sensor_sampling_rate_index",
      "feature/sensor_sampling_length_index", "feature/sensor_feature_enable",
    ]);
    expect(changes.filter((c) => c.pausesStream).map((c) => c.key)).toEqual([
      "raw/current_timestamp_clock", "sound/current_timestamp_clock",
    ]);

    const sensor = await mockClient.telemetry("sensor-1");
    const { result } = await mockClient.submitIioOperation(sensor.sensorId, {
      settings, clientRequestId: "apply-all", expectedRevision: sensor.revision,
      expectedDeviceGeneration: sensor.deviceGeneration!,
    });
    expect(draftFromConfiguration(result!.configuration!)).toEqual(draft);
    for (const [key, value] of Object.entries(expected)) {
      expect(result!.attributes[key].value).toBe(value);
    }
  });

  it("忽略未知值，声音调度和时钟分别按读回能力判断，窗口遵循接口范围", () => {
    const cfg = sampleConfig();
    cfg.schedule.routes.sound.supported = false;
    cfg.schedule.routes.raw.durationMs = null;
    cfg.sensor.baudrate = null;
    const draft = draftFromConfiguration(cfg);
    draft.baudrate = 256000;
    draft.altSound = true;
    draft.clockSound = "monotonic";
    draft.soundDurationMs = 0;
    draft.featureDurationMs = 600_000;
    expect(validateConfigDraft(draft, cfg, "xyzs")).toBeNull();
    expect(buildSettingsMap(diffConfiguration(draft, cfg, "xyzs"))).toEqual({
      "feature/sensor_feature_duration_ms": "600000",
      "sound/current_timestamp_clock": "monotonic",
    });
    cfg.clocks.sound = null;
    cfg.schedule.routes.sound.supported = true;
    expect(validateConfigDraft(draft, cfg, "xyzs")).toContain("声音窗口时长");
    expect(diffConfiguration(draft, cfg, "xyzs").some((c) => c.pausesStream)).toBe(false);
  });

  it("XYZ 型号自动忽略声音路线与特征使能掩码字段", () => {
    const cfg = sampleConfig();
    cfg.schedule.routes.sound.supported = false;
    cfg.sensor.featureEnable.supported = false;
    const draft = draftFromConfiguration(cfg);
    draft.altSound = true;
    draft.featureEnableMask = 7;
    draft.clockSound = "monotonic";
    expect(diffConfiguration(draft, cfg, "xyz")).toEqual([]);
  });
});
