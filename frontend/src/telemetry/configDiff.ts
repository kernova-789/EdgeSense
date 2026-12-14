import type { StructuredConfiguration } from "./types";
import type { SensorModel } from "./iio";
import {
  CLOCK_LABELS,
  FEATURE_ENABLE_BITS,
  MODE_LABELS,
  POLL_MODE_LABELS,
  ROUTE_LABELS,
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

const routeFields = [
  { key: "feature", enabled: "altFeature", duration: "featureDurationMs", clock: "clockFeature" },
  { key: "raw", enabled: "altRaw", duration: "rawDurationMs", clock: "clockRaw" },
  { key: "sound", enabled: "altSound", duration: "soundDurationMs", clock: "clockSound" },
] as const;

// 三条路线的开关和窗口都在 feature 端点，时钟则属于各自的 IIO 端点。
export const CONFIG_ROUTES = routeFields.map((route) => ({
  ...route,
  enabledKey: `feature/sensor_alternating_${route.key}_en`,
  durationKey: `feature/sensor_${route.key}_duration_ms`,
  clockKey: `${route.key}/current_timestamp_clock`,
}));

// 声音调度和声音时钟分别取决于调度能力和时钟读回结果。
export function scheduleRoutes(cfg: StructuredConfiguration, model: SensorModel) {
  return CONFIG_ROUTES.filter(({ key }) =>
    key !== "sound" || (model === "xyzs" && cfg.schedule.routes.sound.supported),
  );
}

export function clockRoutes(cfg: StructuredConfiguration, model: SensorModel) {
  return CONFIG_ROUTES.filter(({ key }) =>
    key !== "sound" || (model === "xyzs" && cfg.clocks.sound !== null),
  );
}

export const adaptiveIntervals = [
  { kind: "min", field: "pollMinMs", current: "minIntervalMs", label: "自适应最短周期" },
  { kind: "max", field: "pollMaxMs", current: "maxIntervalMs", label: "自适应最长周期" },
] as const;

const pollIntervals = [
  { kind: "fixed", field: "pollFixedMs", current: "fixedIntervalMs", label: "固定轮询周期" },
  ...adaptiveIntervals,
] as const;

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
  const active = scheduleRoutes(cfg, model);
  for (const { key, duration } of active) {
    const err = checkInt(draft[duration], minDur, maxDur, `${ROUTE_LABELS[key]}窗口时长`);
    if (err) return err;
  }
  if (!active.some(({ enabled }) => draft[enabled])) {
    return "交替模式下至少须保留一条启用路线（特征 / 振动 / 声音）";
  }

  const { min: minPoll, max: maxPoll } = cfg.poll.intervalRangeMs;
  for (const { field, label } of pollIntervals) {
    const err = checkInt(draft[field], minPoll, maxPoll, label);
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
  const { schedule, poll, sensor, clocks } = cfg;
  const changes: ConfigChangeItem[] = [];

  function add<T extends string | number | boolean>(
    key: string,
    label: string,
    before: T | null,
    after: T,
    format: (value: T) => string,
    impact?: "serial" | "stream",
  ) {
    // 读回失败的字段只有表单默认值，不能据此下发。
    if (before === null || before === after) return;
    changes.push({
      key, label,
      before: format(before),
      after: format(after),
      rawValue: typeof after === "boolean" ? (after ? "1" : "0") : String(after),
      affectsSerial: impact === "serial",
      pausesStream: impact === "stream",
    });
  }

  const ms = (value: number) => `${value} ms`;
  const active = scheduleRoutes(cfg, model);
  add("feature/sensor_acquisition_mode", "采集模式", schedule.mode, draft.mode,
    (mode) => MODE_LABELS[mode] || mode);
  for (const { key, enabled, enabledKey } of active) {
    add(enabledKey, `交替路线：${ROUTE_LABELS[key]}`,
      schedule.routes[key].alternatingEnabled, draft[enabled], (value) => value ? "开启" : "关闭");
  }
  for (const { key, duration, durationKey } of active) {
    add(durationKey, `${ROUTE_LABELS[key]}窗口时长`,
      schedule.routes[key].durationMs, draft[duration], ms);
  }
  add("feature/sensor_raw_batch_samples", "原始默认批次点数", schedule.rawBatchSamples,
    draft.rawBatchSamples, (value) => `${value} 点`);

  add("feature/sensor_poll_mode", "特征轮询模式", poll.mode, draft.pollMode,
    (mode) => POLL_MODE_LABELS[mode] || mode);
  for (const { kind, field, current, label } of pollIntervals) {
    add(`feature/sensor_poll_${kind}_interval_ms`, label, poll[current], draft[field], ms);
  }

  add("feature/sensor_baudrate", "串口波特率", sensor.baudrate, draft.baudrate,
    (value) => `${value.toLocaleString()} bps`, "serial");
  add("feature/sensor_sampling_rate_index", "传感器采样率",
    sensor.samplingRateIndex, draft.samplingRateIndex, (index) => {
      const rate = sensor.availableSamplingRates.find((item) => item.index === index);
      return rate ? `${rate.frequencyHz} Hz (索引 ${index})` : `索引 ${index}`;
    }, "serial");
  add("feature/sensor_sampling_length_index", "内部采样长度",
    sensor.samplingLengthIndex, draft.samplingLengthIndex, (index) => {
      const length = sensor.availableSamplingLengths.find((item) => item.index === index);
      return length ? `${length.samples} 点 (索引 ${index})` : `索引 ${index}`;
    }, "serial");
  if (model === "xyzs" && sensor.featureEnable.supported) {
    add("feature/sensor_feature_enable", "特征计算使能掩码",
      sensor.featureEnable.mask, draft.featureEnableMask, (mask) => {
        const count = FEATURE_ENABLE_BITS.filter((bit) => (mask & bit.mask) !== 0).length;
        return `${mask} (启用 ${count}/${FEATURE_ENABLE_BITS.length} 项)`;
      }, "serial");
  }

  for (const { key, clock, clockKey } of clockRoutes(cfg, model)) {
    const label = key === "raw" ? "振动" : ROUTE_LABELS[key];
    add(clockKey, `${label}设备时间戳时钟`, clocks[key], draft[clock],
      (value) => CLOCK_LABELS[value] || value, key === "feature" ? undefined : "stream");
  }
  return changes;
}

export function buildSettingsMap(changes: ConfigChangeItem[]): Record<string, string> {
  return Object.fromEntries(changes.map((item) => [item.key, item.rawValue]));
}
