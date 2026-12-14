import type { StructuredConfiguration } from "./types";
import type { SensorModel } from "./iio";
import {
  CLOCK_LABELS,
  FEATURE_ENABLE_BITS,
  MODE_LABELS,
  POLL_MODE_LABELS,
} from "../utils/format";

export interface ConfigDraft {
  mode: string;
  altFeature: boolean;
  altRaw: boolean;
  altSound: boolean;
  featureDurationMs: number;
  rawDurationMs: number;
  soundDurationMs: number;
  rawBatchSamples: number;
  pollMode: string;
  pollFixedMs: number;
  pollMinMs: number;
  pollMaxMs: number;
  baudrate: number;
  samplingRateIndex: number;
  samplingLengthIndex: number;
  featureEnableMask: number;
  clockFeature: string;
  clockRaw: string;
  clockSound: string;
}

export interface ConfigChangeItem {
  key: string;
  label: string;
  before: string;
  after: string;
  rawValue: string;
  affectsSerial: boolean;
  pausesStream: boolean;
}

export function draftFromConfiguration(cfg: StructuredConfiguration): ConfigDraft {
  return {
    mode: cfg.schedule.mode ?? "alternating",
    altFeature: cfg.schedule.routes.feature.alternatingEnabled ?? true,
    altRaw: cfg.schedule.routes.raw.alternatingEnabled ?? true,
    altSound: cfg.schedule.routes.sound.alternatingEnabled ?? false,
    featureDurationMs: cfg.schedule.routes.feature.durationMs ?? 5000,
    rawDurationMs: cfg.schedule.routes.raw.durationMs ?? 5000,
    soundDurationMs: cfg.schedule.routes.sound.durationMs ?? 5000,
    rawBatchSamples: cfg.schedule.rawBatchSamples ?? 1024,
    pollMode: cfg.poll.mode ?? "fixed",
    pollFixedMs: cfg.poll.fixedIntervalMs ?? 1000,
    pollMinMs: cfg.poll.minIntervalMs ?? 500,
    pollMaxMs: cfg.poll.maxIntervalMs ?? 5000,
    baudrate: cfg.sensor.baudrate ?? 128000,
    samplingRateIndex: cfg.sensor.samplingRateIndex ?? 6,
    samplingLengthIndex: cfg.sensor.samplingLengthIndex ?? 0,
    featureEnableMask: cfg.sensor.featureEnable.mask ?? 63,
    clockFeature: cfg.clocks.feature ?? "realtime",
    clockRaw: cfg.clocks.raw ?? "realtime",
    clockSound: cfg.clocks.sound ?? "realtime",
  };
}

export function validateConfigDraft(
  draft: ConfigDraft,
  cfg: StructuredConfiguration,
  model: SensorModel,
): string | null {
  const { min: minDur, max: maxDur } = cfg.schedule.durationRangeMs;
  const checkInt = (v: number, lo: number, hi: number, name: string) => {
    if (!Number.isInteger(v) || v < lo || v > hi) {
      return `${name}须为 ${lo} 至 ${hi} 之间的整数`;
    }
    return null;
  };
  const durChecks: Array<[number, string]> = [
    [draft.featureDurationMs, "特征窗口时长"],
    [draft.rawDurationMs, "原始振动窗口时长"],
  ];
  if (model === "xyzs" && cfg.schedule.routes.sound.supported) {
    durChecks.push([draft.soundDurationMs, "声音窗口时长"]);
  }
  for (const [val, name] of durChecks) {
    const err = checkInt(val, minDur, maxDur, name);
    if (err) return err;
  }

  const enabledAltCount =
    (draft.altFeature ? 1 : 0) +
    (draft.altRaw ? 1 : 0) +
    (model === "xyzs" && cfg.schedule.routes.sound.supported && draft.altSound ? 1 : 0);
  if (enabledAltCount === 0) {
    return "交替模式下至少须保留一条启用路线（特征 / 振动 / 声音）";
  }

  const { min: minPoll, max: maxPoll } = cfg.poll.intervalRangeMs;
  for (const [val, name] of [
    [draft.pollFixedMs, "固定轮询周期"],
    [draft.pollMinMs, "自适应最短周期"],
    [draft.pollMaxMs, "自适应最长周期"],
  ] as Array<[number, string]>) {
    const err = checkInt(val, minPoll, maxPoll, name);
    if (err) return err;
  }
  if (draft.pollMinMs > draft.pollMaxMs) {
    return "自适应最短周期不能大于最长周期";
  }

  if (
    cfg.sensor.featureEnable.supported &&
    (!Number.isInteger(draft.featureEnableMask) ||
      draft.featureEnableMask < 0 ||
      draft.featureEnableMask > 63)
  ) {
    return "特征使能掩码须在 0 至 63 之间";
  }
  return null;
}

export function diffConfiguration(
  draft: ConfigDraft,
  cfg: StructuredConfiguration,
  model: SensorModel,
): ConfigChangeItem[] {
  const changes: ConfigChangeItem[] = [];
  const push = (
    key: string,
    label: string,
    before: string,
    after: string,
    rawValue: string,
    affectsSerial = false,
    pausesStream = false,
  ) => {
    changes.push({ key, label, before, after, rawValue, affectsSerial, pausesStream });
  };

  if (cfg.schedule.mode !== null && draft.mode !== cfg.schedule.mode) {
    push(
      "feature/sensor_acquisition_mode",
      "采集模式",
      MODE_LABELS[cfg.schedule.mode] || cfg.schedule.mode,
      MODE_LABELS[draft.mode] || draft.mode,
      draft.mode,
    );
  }
  if (
    cfg.schedule.routes.feature.alternatingEnabled !== null &&
    draft.altFeature !== cfg.schedule.routes.feature.alternatingEnabled
  ) {
    push(
      "feature/sensor_alternating_feature_en",
      "交替路线：特征",
      cfg.schedule.routes.feature.alternatingEnabled ? "开启" : "关闭",
      draft.altFeature ? "开启" : "关闭",
      draft.altFeature ? "1" : "0",
    );
  }
  if (
    cfg.schedule.routes.raw.alternatingEnabled !== null &&
    draft.altRaw !== cfg.schedule.routes.raw.alternatingEnabled
  ) {
    push(
      "feature/sensor_alternating_raw_en",
      "交替路线：原始振动",
      cfg.schedule.routes.raw.alternatingEnabled ? "开启" : "关闭",
      draft.altRaw ? "开启" : "关闭",
      draft.altRaw ? "1" : "0",
    );
  }
  if (
    model === "xyzs" &&
    cfg.schedule.routes.sound.supported &&
    cfg.schedule.routes.sound.alternatingEnabled !== null &&
    draft.altSound !== cfg.schedule.routes.sound.alternatingEnabled
  ) {
    push(
      "feature/sensor_alternating_sound_en",
      "交替路线：声音",
      cfg.schedule.routes.sound.alternatingEnabled ? "开启" : "关闭",
      draft.altSound ? "开启" : "关闭",
      draft.altSound ? "1" : "0",
    );
  }
  if (
    cfg.schedule.routes.feature.durationMs !== null &&
    draft.featureDurationMs !== cfg.schedule.routes.feature.durationMs
  ) {
    push(
      "feature/sensor_feature_duration_ms",
      "特征窗口时长",
      `${cfg.schedule.routes.feature.durationMs} ms`,
      `${draft.featureDurationMs} ms`,
      String(draft.featureDurationMs),
    );
  }
  if (
    cfg.schedule.routes.raw.durationMs !== null &&
    draft.rawDurationMs !== cfg.schedule.routes.raw.durationMs
  ) {
    push(
      "feature/sensor_raw_duration_ms",
      "原始振动窗口时长",
      `${cfg.schedule.routes.raw.durationMs} ms`,
      `${draft.rawDurationMs} ms`,
      String(draft.rawDurationMs),
    );
  }
  if (
    model === "xyzs" &&
    cfg.schedule.routes.sound.supported &&
    cfg.schedule.routes.sound.durationMs !== null &&
    draft.soundDurationMs !== cfg.schedule.routes.sound.durationMs
  ) {
    push(
      "feature/sensor_sound_duration_ms",
      "声音窗口时长",
      `${cfg.schedule.routes.sound.durationMs} ms`,
      `${draft.soundDurationMs} ms`,
      String(draft.soundDurationMs),
    );
  }
  if (
    cfg.schedule.rawBatchSamples !== null &&
    draft.rawBatchSamples !== cfg.schedule.rawBatchSamples
  ) {
    push(
      "feature/sensor_raw_batch_samples",
      "原始默认批次点数",
      `${cfg.schedule.rawBatchSamples} 点`,
      `${draft.rawBatchSamples} 点`,
      String(draft.rawBatchSamples),
    );
  }

  // Poll policy
  if (cfg.poll.mode !== null && draft.pollMode !== cfg.poll.mode) {
    push(
      "feature/sensor_poll_mode",
      "特征轮询模式",
      POLL_MODE_LABELS[cfg.poll.mode] || cfg.poll.mode,
      POLL_MODE_LABELS[draft.pollMode] || draft.pollMode,
      draft.pollMode,
    );
  }
  if (cfg.poll.fixedIntervalMs !== null && draft.pollFixedMs !== cfg.poll.fixedIntervalMs) {
    push(
      "feature/sensor_poll_fixed_interval_ms",
      "固定轮询周期",
      `${cfg.poll.fixedIntervalMs} ms`,
      `${draft.pollFixedMs} ms`,
      String(draft.pollFixedMs),
    );
  }
  if (cfg.poll.minIntervalMs !== null && draft.pollMinMs !== cfg.poll.minIntervalMs) {
    push(
      "feature/sensor_poll_min_interval_ms",
      "自适应最短周期",
      `${cfg.poll.minIntervalMs} ms`,
      `${draft.pollMinMs} ms`,
      String(draft.pollMinMs),
    );
  }
  if (cfg.poll.maxIntervalMs !== null && draft.pollMaxMs !== cfg.poll.maxIntervalMs) {
    push(
      "feature/sensor_poll_max_interval_ms",
      "自适应最长周期",
      `${cfg.poll.maxIntervalMs} ms`,
      `${draft.pollMaxMs} ms`,
      String(draft.pollMaxMs),
    );
  }

  // Serial sensor hardware registers
  if (cfg.sensor.baudrate !== null && draft.baudrate !== cfg.sensor.baudrate) {
    push(
      "feature/sensor_baudrate",
      "串口波特率",
      `${cfg.sensor.baudrate.toLocaleString()} bps`,
      `${draft.baudrate.toLocaleString()} bps`,
      String(draft.baudrate),
      true,
    );
  }
  if (
    cfg.sensor.samplingRateIndex !== null &&
    draft.samplingRateIndex !== cfg.sensor.samplingRateIndex
  ) {
    const rateLabel = (idx: number) => {
      const found = cfg.sensor.availableSamplingRates.find((r) => r.index === idx);
      return found ? `${found.frequencyHz} Hz (索引 ${idx})` : `索引 ${idx}`;
    };
    push(
      "feature/sensor_sampling_rate_index",
      "传感器采样率",
      rateLabel(cfg.sensor.samplingRateIndex),
      rateLabel(draft.samplingRateIndex),
      String(draft.samplingRateIndex),
      true,
    );
  }
  if (
    cfg.sensor.samplingLengthIndex !== null &&
    draft.samplingLengthIndex !== cfg.sensor.samplingLengthIndex
  ) {
    const lenLabel = (idx: number) => {
      const found = cfg.sensor.availableSamplingLengths.find((l) => l.index === idx);
      return found ? `${found.samples} 点 (索引 ${idx})` : `索引 ${idx}`;
    };
    push(
      "feature/sensor_sampling_length_index",
      "内部采样长度",
      lenLabel(cfg.sensor.samplingLengthIndex),
      lenLabel(draft.samplingLengthIndex),
      String(draft.samplingLengthIndex),
      true,
    );
  }
  if (
    model === "xyzs" &&
    cfg.sensor.featureEnable.supported &&
    cfg.sensor.featureEnable.mask !== null &&
    draft.featureEnableMask !== cfg.sensor.featureEnable.mask
  ) {
    const describeMask = (mask: number) => {
      const active = FEATURE_ENABLE_BITS.filter((b) => (mask & b.mask) !== 0).length;
      return `${mask} (启用 ${active}/6 项)`;
    };
    push(
      "feature/sensor_feature_enable",
      "特征计算使能掩码",
      describeMask(cfg.sensor.featureEnable.mask),
      describeMask(draft.featureEnableMask),
      String(draft.featureEnableMask),
      true,
    );
  }

  // Clocks
  if (cfg.clocks.feature !== null && draft.clockFeature !== cfg.clocks.feature) {
    push(
      "feature/current_timestamp_clock",
      "特征设备时间戳时钟",
      CLOCK_LABELS[cfg.clocks.feature] || cfg.clocks.feature,
      CLOCK_LABELS[draft.clockFeature] || draft.clockFeature,
      draft.clockFeature,
    );
  }
  if (cfg.clocks.raw !== null && draft.clockRaw !== cfg.clocks.raw) {
    push(
      "raw/current_timestamp_clock",
      "振动设备时间戳时钟",
      CLOCK_LABELS[cfg.clocks.raw] || cfg.clocks.raw,
      CLOCK_LABELS[draft.clockRaw] || draft.clockRaw,
      draft.clockRaw,
      false,
      true,
    );
  }
  if (
    model === "xyzs" &&
    cfg.clocks.sound !== null &&
    draft.clockSound !== cfg.clocks.sound
  ) {
    push(
      "sound/current_timestamp_clock",
      "声音设备时间戳时钟",
      CLOCK_LABELS[cfg.clocks.sound] || cfg.clocks.sound,
      CLOCK_LABELS[draft.clockSound] || draft.clockSound,
      draft.clockSound,
      false,
      true,
    );
  }

  return changes;
}

export function buildSettingsMap(changes: ConfigChangeItem[]): Record<string, string> {
  return Object.fromEntries(changes.map((item) => [item.key, item.rawValue]));
}
