import type {
  AlarmRecord,
  AppSnapshot,
  AuditOperation,
  BackupResult,
  CreateReplayEventPayload,
  EdgeClient,
  HealthLive,
  HealthReady,
  HistoryOverview,
  HistoryPage,
  HistoryPlot,
  HistoryRecord,
  HistorySeries,
  HistoryStatus,
  Machine,
  MaintainResult,
  MonitoringState,
  ReplayEvent,
  ReplayEventsPage,
  ReviseReplayEventPayload,
  SensorBinding,
  SensorSummary,
  SliceResult,
  VibrationEvaluation,
  WorkRecord,
} from "./types";
import {
  BAUD_RATES,
  getFeatureDefinitions,
  SAMPLE_RATES,
  type SensorModel,
} from "../telemetry/iio";
import type {
  AttributeCapability,
  DeviceCapabilities,
  DeviceOperation,
  IioValue,
  LatestValue,
  RawBatch,
  SensorTelemetry,
  ServiceCapabilities,
  SoundBatch,
  StructuredConfiguration,
} from "../telemetry/types";
import { FEATURE_ENABLE_BITS } from "../utils/format";

const SERVICE_CAPS: ServiceCapabilities = {
  readOnly: false,
  featureObservation: true,
  featureCapture: true,
  rawCapture: true,
  soundCapture: true,
  configuration: true,
  historyStorage: true,
  firmwareUpdate: false,
  assetManagement: true,
  alarmAcknowledgement: true,
};

const ONLINE_CAPS: DeviceCapabilities = {
  featureObservation: { supported: true, available: true, reason: "" },
  featureCapture: { supported: true, available: true, reason: "" },
  rawCapture: { supported: true, available: true, reason: "" },
  soundCapture: { supported: true, available: true, reason: "" },
  configuration: { supported: true, available: true, reason: "" },
  firmwareUpdate: { supported: false, available: false, reason: "not_implemented" },
};

const OFFLINE_CAPS: DeviceCapabilities = {
  featureObservation: { supported: true, available: false, reason: "device_missing" },
  featureCapture: { supported: true, available: false, reason: "sensor_offline" },
  rawCapture: { supported: true, available: false, reason: "sensor_offline" },
  soundCapture: { supported: true, available: false, reason: "sensor_offline" },
  configuration: { supported: true, available: false, reason: "sensor_offline" },
  firmwareUpdate: { supported: false, available: false, reason: "not_implemented" },
};

const LENGTH_SAMPLES = [2048, 4096, 8192, 16384];

interface MockSensorState {
  id: string;
  name: string;
  port: string;
  model: SensorModel;
  online: boolean;
  revision: string;
  deviceGeneration: string;
  config: StructuredConfiguration;
  configVersion: number;
  rawBatchSeq: number;
  soundBatchSeq: number;
  rawBatch: RawBatch | null;
  soundBatch: SoundBatch | null;
}

function makeDefaultConfig(): StructuredConfiguration {
  return {
    schedule: {
      mode: "alternating",
      availableModes: ["alternating", "feature", "raw", "sound", "off"],
      durationRangeMs: { min: 1000, max: 600_000 },
      routes: {
        feature: { supported: true, alternatingEnabled: true, durationMs: 5000 },
        raw: { supported: true, alternatingEnabled: true, durationMs: 5000 },
        sound: { supported: true, alternatingEnabled: true, durationMs: 5000 },
      },
      rawBatchSamples: 1024,
      availableRawBatchSamples: [1024, 2048, 4096, 8192, 16384, 32768],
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
      availableBaudrates: [...BAUD_RATES],
      samplingRateIndex: 6,
      samplingFrequencyHz: SAMPLE_RATES[6]!,
      availableSamplingRates: SAMPLE_RATES.map((frequencyHz, index) => ({ index, frequencyHz })),
      samplingLengthIndex: 0,
      availableSamplingLengths: LENGTH_SAMPLES.map((samples, index) => ({ index, samples })),
      featureEnable: {
        supported: true,
        mask: 63,
        range: { min: 0, max: 63 },
        flags: Object.fromEntries(FEATURE_ENABLE_BITS.map((b) => [b.key, true])),
      },
      parameterSwitch: "0",
      firmwareVersion: 204,
    },
    clocks: {
      availableClocks: ["realtime", "monotonic", "monotonic_raw", "boottime", "tai"],
      feature: "realtime",
      raw: "realtime",
      sound: "realtime",
    },
  };
}

function synthRawBatch(
  seq: number,
  sampleRate: number,
  samples: number,
  source: "manual" | "automatic",
  operationId = "",
): RawBatch {
  const phase = seq * 0.43;
  const x = new Array<number>(samples);
  const y = new Array<number>(samples);
  const z = new Array<number>(samples);
  for (let i = 0; i < samples; i += 1) {
    const t = i / sampleRate;
    x[i] =
      1.65 * Math.sin(2 * Math.PI * 50 * t + phase) +
      0.52 * Math.sin(2 * Math.PI * 150 * t + phase * 1.4) +
      0.24 * Math.sin(2 * Math.PI * 320 * t) +
      0.06 * Math.sin(2 * Math.PI * 1120 * t);
    y[i] =
      1.18 * Math.sin(2 * Math.PI * 50 * t + phase + 1.05) +
      0.38 * Math.sin(2 * Math.PI * 100 * t) +
      0.19 * Math.sin(2 * Math.PI * 410 * t);
    z[i] =
      0.88 * Math.sin(2 * Math.PI * 50 * t + phase + 2.1) +
      0.31 * Math.sin(2 * Math.PI * 250 * t) +
      0.14 * Math.sin(2 * Math.PI * 640 * t);
  }
  return {
    id: `raw-batch-${seq}`,
    source,
    operationId,
    at: new Date().toISOString(),
    sampleRate,
    expectedSamples: samples,
    complete: true,
    unit: "m/s²",
    sourceClock: "realtime",
    axes: { x, y, z },
    quality: {
      packets: Math.ceil(samples / 64),
      elapsedMs: Math.round((samples / sampleRate) * 1000) + 12,
      sequenceGaps: 0,
      crcErrors: 0,
      frameErrors: 0,
      bufferDrops: 0,
      ignoredBytes: 0,
      drainSequenceGaps: 0,
      drainCrcErrors: 0,
    },
  };
}

function synthSoundBatch(
  seq: number,
  revision: string,
  deviceGeneration: string,
  source: "manual" | "automatic",
  operationId = "",
): SoundBatch {
  const samples = new Array<number>(4096);
  const phase = seq * 0.31;
  for (let i = 0; i < 4096; i += 1) {
    const t = i / 16000;
    const value =
      1420 * Math.sin(2 * Math.PI * 1000 * t + phase) +
      580 * Math.sin(2 * Math.PI * 2400 * t + phase * 0.6) +
      260 * Math.sin(2 * Math.PI * 4200 * t) +
      95 * Math.sin(2 * Math.PI * 310 * t);
    samples[i] = Math.round(value);
  }
  const nowNs = BigInt(Date.now()) * 1_000_000n;
  return {
    id: `sound-batch-${seq}`,
    source,
    operationId,
    revision,
    deviceGeneration,
    at: new Date().toISOString(),
    timeBasis: "host_completed",
    sampleRate: 16000,
    expectedSamples: 4096,
    unit: "count",
    complete: true,
    samples,
    sourceClock: "realtime",
    firstIioTimestampNs: String(nowNs - 256_000_000n),
    lastIioTimestampNs: String(nowNs),
    quality: {
      packets: 64,
      sequenceGaps: 0,
      crcErrors: 0,
      ignoredBytes: 0,
      bufferDrops: 0,
      driverError: 0,
      receivedSamples: 4096,
    },
  };
}

function synthLatestFeatures(model: SensorModel, nowMs: number): Record<string, LatestValue> {
  const at = new Date(nowMs).toISOString();
  const wave = Math.sin(nowMs / 4000);
  const wave2 = Math.cos(nowMs / 2700);
  const baseValues: Record<string, number> = {
    temp: 34.6 + wave * 0.45,
    accel_x_rms: 1.54 + wave * 0.08,
    accel_y_rms: 1.12 + wave2 * 0.06,
    accel_z_rms: 0.86 + wave * 0.05,
    accel_x_peak: 3.12 + wave * 0.14,
    accel_y_peak: 2.34 + wave2 * 0.11,
    accel_z_peak: 1.78 + wave * 0.09,
    accel_x_peak_to_peak: 6.18 + wave * 0.25,
    accel_y_peak_to_peak: 4.62 + wave2 * 0.2,
    accel_z_peak_to_peak: 3.51 + wave * 0.18,
    accel_x_high_freq_rms: 0.72 + wave * 0.04,
    accel_y_high_freq_rms: 0.56 + wave2 * 0.03,
    accel_z_high_freq_rms: 0.44 + wave * 0.02,
    velocity_x_rms: 2.18 + wave * 0.12,
    velocity_y_rms: 1.74 + wave2 * 0.09,
    velocity_z_rms: 1.32 + wave * 0.07,
    velocity_x_low_freq_rms: 1.85 + wave * 0.09,
    velocity_y_low_freq_rms: 1.41 + wave2 * 0.07,
    velocity_z_low_freq_rms: 1.09 + wave * 0.05,
    index_x_kurtosis: 3.12 + wave * 0.15,
    index_y_kurtosis: 2.94 + wave2 * 0.12,
    index_z_kurtosis: 2.86 + wave * 0.1,
    count0_sound_rms_db: 62.4 + wave * 1.1,
    count1_sound_peak_db: 71.8 + wave2 * 1.4,
    count2_sound_peak_to_peak_db: 74.2 + wave * 1.3,
    count3_zero_crossing_rate_percent: 18 + Math.round(wave * 2),
    count4_spectral_centroid_hz: 1240 + Math.round(wave2 * 45),
    count5_spectral_spread_hz: 680 + Math.round(wave * 30),
    count6_spectral_entropy_percent: 58 + Math.round(wave2 * 3),
    count7_spectral_flatness_percent: 24 + Math.round(wave * 2),
    count8_band1_energy_percent: 38,
    count9_band2_energy_percent: 29,
    count10_band3_energy_percent: 19,
    count11_band4_energy_percent: 14,
  };

  const result: Record<string, LatestValue> = {};
  for (const def of getFeatureDefinitions(model)) {
    const value = baseValues[def.key] ?? 1.0;
    const rawCount = Math.round(value / def.scale);
    result[def.key] = {
      raw: rawCount,
      scale: def.scale,
      offset: 0,
      iioValue: value,
      iioUnit: def.unit,
      value: Number(value.toFixed(3)),
      unit: def.unit,
      at,
    };
  }
  return result;
}

function buildAttributes(sensor: MockSensorState): {
  attributes: Record<string, IioValue>;
  capabilities: Record<string, AttributeCapability>;
} {
  const at = new Date().toISOString();
  const c = sensor.config;
  const pairs: Array<[string, string, "read" | "readwrite" | "write", "periodic" | "session" | "slow" | "never"]> = [
    ["feature/sensor_online", sensor.online ? "1" : "0", "read", "periodic"],
    ["feature/sensor_acquisition_mode", c.schedule.mode ?? "alternating", "readwrite", "session"],
    ["feature/sensor_acquisition_mode_available", c.schedule.availableModes.join(" "), "read", "session"],
    ["feature/sensor_alternating_feature_en", c.schedule.routes.feature.alternatingEnabled ? "1" : "0", "readwrite", "session"],
    ["feature/sensor_alternating_raw_en", c.schedule.routes.raw.alternatingEnabled ? "1" : "0", "readwrite", "session"],
    ["feature/sensor_alternating_sound_en", c.schedule.routes.sound.alternatingEnabled ? "1" : "0", "readwrite", "session"],
    ["feature/sensor_feature_duration_ms", String(c.schedule.routes.feature.durationMs ?? 5000), "readwrite", "session"],
    ["feature/sensor_raw_duration_ms", String(c.schedule.routes.raw.durationMs ?? 5000), "readwrite", "session"],
    ["feature/sensor_sound_duration_ms", String(c.schedule.routes.sound.durationMs ?? 5000), "readwrite", "session"],
    ["feature/sensor_raw_batch_samples", String(c.schedule.rawBatchSamples ?? 1024), "readwrite", "session"],
    ["feature/sensor_poll_mode", c.poll.mode ?? "fixed", "readwrite", "session"],
    ["feature/sensor_poll_interval_ms", String(c.poll.effectiveIntervalMs ?? 1000), "read", "periodic"],
    ["feature/sensor_poll_fixed_interval_ms", String(c.poll.fixedIntervalMs ?? 1000), "readwrite", "session"],
    ["feature/sensor_poll_min_interval_ms", String(c.poll.minIntervalMs ?? 500), "readwrite", "session"],
    ["feature/sensor_poll_max_interval_ms", String(c.poll.maxIntervalMs ?? 5000), "readwrite", "session"],
    ["feature/sensor_baudrate", String(c.sensor.baudrate ?? 128000), "readwrite", "session"],
    ["feature/sensor_sampling_rate_index", String(c.sensor.samplingRateIndex ?? 6), "readwrite", "session"],
    ["feature/sensor_sampling_frequency", String(c.sensor.samplingFrequencyHz ?? 5333.4), "read", "session"],
    ["feature/sensor_sampling_length_index", String(c.sensor.samplingLengthIndex ?? 0), "readwrite", "session"],
    ["feature/sensor_feature_enable", String(c.sensor.featureEnable.mask ?? 63), "readwrite", "session"],
    ["feature/sensor_firmware_version", String(c.sensor.firmwareVersion ?? 204), "read", "slow"],
    ["feature/sensor_modbus_crc_valid_candidates", "1420", "read", "periodic"],
    ["feature/sensor_modbus_crc_rejected_candidates", "0", "read", "periodic"],
    ["feature/current_timestamp_clock", c.clocks.feature ?? "realtime", "readwrite", "session"],
    ["raw/current_timestamp_clock", c.clocks.raw ?? "realtime", "readwrite", "session"],
    ["sound/current_timestamp_clock", c.clocks.sound ?? "realtime", "readwrite", "session"],
    ["feature/sensor_feature_capture", "", "write", "never"],
    ["feature/sensor_raw_capture", "", "write", "never"],
    ["feature/sensor_sound_capture", "", "write", "never"],
  ];

  const attributes: Record<string, IioValue> = {};
  const capabilities: Record<string, AttributeCapability> = {};
  for (const [key, val, access, readPolicy] of pairs) {
    attributes[key] = {
      value: sensor.online && access !== "write" ? val : null,
      at: sensor.online ? at : "",
    };
    capabilities[key] = {
      supported: true,
      present: sensor.online,
      access,
      readPolicy,
      required: true,
      reason: sensor.online ? "" : "device_missing",
    };
  }
  return { attributes, capabilities };
}

class MockBackendState {
  sensors: MockSensorState[];
  machines: Machine[];
  bindings: Record<string, SensorBinding>;
  work: WorkRecord[];
  alarms: AlarmRecord[];
  operations: AuditOperation[];
  replayEvents: ReplayEvent[];
  deviceOps = new Map<string, DeviceOperation>();
  opSeq = 1;
  maintenanceRuns = 2;

  constructor() {
    const cfg1 = makeDefaultConfig();
    const cfg2 = makeDefaultConfig();
    this.sensors = [
      {
        id: "sensor-1",
        name: "1# 主驱动电机轴承温振声",
        port: "RS485-1",
        model: "xyzs",
        online: true,
        revision: "cfg-a19f02",
        deviceGeneration: "gen-0001",
        config: cfg1,
        configVersion: 1,
        rawBatchSeq: 12,
        soundBatchSeq: 4,
        rawBatch: synthRawBatch(12, 5333.4, 1024, "automatic"),
        soundBatch: synthSoundBatch(4, "cfg-a19f02", "gen-0001", "automatic"),
      },
      {
        id: "sensor-2",
        name: "2# 备用 RS485 通道",
        port: "RS485-2",
        model: "xyzs",
        online: false,
        revision: "cfg-b42d18",
        deviceGeneration: "gen-0000",
        config: cfg2,
        configVersion: 0,
        rawBatchSeq: 0,
        soundBatchSeq: 0,
        rawBatch: null,
        soundBatch: null,
      },
    ];
    this.machines = [
      {
        id: "machine-1",
        name: "1# 离心风机主电机",
        kind: "三相异步电动机",
        location: "一号车间 · 东侧泵房",
        ratedPowerKw: 75,
        ratedRpm: 1480,
      },
    ];
    const nowUs = Date.now() * 1000;
    this.bindings = {
      "sensor-1": {
        sensorId: "sensor-1",
        machineId: "machine-1",
        point: "驱动端水平轴承座",
        nonRotating: true,
        verification: "磁座紧固校验合格 · 2026-12",
        atUs: nowUs - 3600_000_000,
      },
    };
    this.work = [
      {
        id: "work-1",
        machineId: "machine-1",
        kind: "steady",
        rpm: 1480,
        loadPercent: 82,
        note: "正常带载稳态运行",
        actor: "operator",
        at: new Date(Date.now() - 1800_000).toISOString(),
        atUs: nowUs - 1800_000_000,
      },
    ];
    this.alarms = [
      {
        id: "monitor-sensor-2:offline-1",
        ruleKey: "sensor-2:offline",
        eventType: "offline",
        sensorId: "sensor-2",
        dataType: "",
        title: "传感器离线",
        source: "监测规则",
        detail: "RS485-2 通道连续未取得在线状态",
        basis: "在线连通性监测",
        at: new Date(Date.now() - 600_000).toISOString(),
        startUs: nowUs - 600_000_000,
        endUs: nowUs,
        condition: "active",
        acknowledged: false,
        severity: "warning",
      },
    ];
    this.operations = [
      {
        id: "audit-1",
        at: new Date(Date.now() - 900_000).toISOString(),
        message: "operator · 初始化测点绑定 sensor-1 -> machine-1",
        actor: "operator",
        sensorId: "sensor-1",
        state: "succeeded",
      },
    ];
    this.replayEvents = [
      {
        id: "ev-demo-1",
        sensorId: "sensor-1",
        dataType: "velocity_x_rms",
        startUs: nowUs - 2_400_000_000,
        endUs: nowUs - 2_100_000_000,
        assessment: "warning",
        severity: "warning",
        eventType: "vibration.transient",
        description: "启动升速阶段短暂速度烈度升高，随后回落至 A/B 分区。",
        source: "edgesense.monitor",
        modelVersion: "GB/T 6075.3-2011 · 刚性支承",
        confidence: 0.94,
        revision: 1,
        previousRevision: 0,
        action: "created",
        revoked: false,
        confirmed: true,
        confirmedAtUs: nowUs - 1_900_000_000,
        confirmedBy: "operator",
        note: "核查确认为正常启机工况",
        operation: {
          requestId: "req-demo-1",
          timestampUs: nowUs - 2_100_000_000,
          actor: "monitor",
          reason: "规则触发",
        },
      },
    ];
  }

  evaluationsFor(sensorId: string, latest: Record<string, LatestValue>): VibrationEvaluation[] {
    if (sensorId !== "sensor-1") return [];
    const vx = latest.velocity_x_rms?.value ?? 2.18;
    const vy = latest.velocity_y_rms?.value ?? 1.74;
    const pickZone = (v: number, b: [number, number, number]) =>
      v < b[0] ? "A" : v < b[1] ? "B" : v < b[2] ? "C" : "D";
    const nowUs = Date.now() * 1000;
    return [
      {
        standard: "GB/T 6075.3-2011",
        basis: "工业机械 · 第2类（15–300 kW）",
        group: "第2类",
        support: "刚性支承",
        channel: "velocity_x_rms",
        lowHz: 10,
        highHz: 1000,
        boundariesMmS: [1.4, 2.8, 4.5],
        zone: pickZone(vx, [1.4, 2.8, 4.5]),
        reason: "",
        velocityMmS: vx,
        sampleUs: nowUs,
      },
      {
        standard: "GB/T 41850.1-2022",
        basis: "通用旋转机械 · 水平轴承座",
        group: "第2类",
        support: "刚性支承",
        channel: "velocity_y_rms",
        lowHz: 10,
        highHz: 1000,
        boundariesMmS: [1.4, 2.8, 4.5],
        zone: pickZone(vy, [1.4, 2.8, 4.5]),
        reason: "",
        velocityMmS: vy,
        sampleUs: nowUs,
      },
    ];
  }

  applySetting(sensor: MockSensorState, key: string, value: string) {
    const c = sensor.config;
    switch (key) {
      case "feature/sensor_acquisition_mode":
        c.schedule.mode = value;
        break;
      case "feature/sensor_alternating_feature_en":
        c.schedule.routes.feature.alternatingEnabled = value === "1";
        break;
      case "feature/sensor_alternating_raw_en":
        c.schedule.routes.raw.alternatingEnabled = value === "1";
        break;
      case "feature/sensor_alternating_sound_en":
        c.schedule.routes.sound.alternatingEnabled = value === "1";
        break;
      case "feature/sensor_feature_duration_ms":
        c.schedule.routes.feature.durationMs = Number(value);
        break;
      case "feature/sensor_raw_duration_ms":
        c.schedule.routes.raw.durationMs = Number(value);
        break;
      case "feature/sensor_sound_duration_ms":
        c.schedule.routes.sound.durationMs = Number(value);
        break;
      case "feature/sensor_raw_batch_samples":
        c.schedule.rawBatchSamples = Number(value);
        break;
      case "feature/sensor_poll_mode":
        c.poll.mode = value;
        break;
      case "feature/sensor_poll_fixed_interval_ms":
        c.poll.fixedIntervalMs = Number(value);
        c.poll.effectiveIntervalMs = Number(value);
        break;
      case "feature/sensor_poll_min_interval_ms":
        c.poll.minIntervalMs = Number(value);
        break;
      case "feature/sensor_poll_max_interval_ms":
        c.poll.maxIntervalMs = Number(value);
        break;
      case "feature/sensor_baudrate":
        c.sensor.baudrate = Number(value);
        break;
      case "feature/sensor_sampling_rate_index": {
        const idx = Number(value);
        c.sensor.samplingRateIndex = idx;
        c.sensor.samplingFrequencyHz = SAMPLE_RATES[idx] ?? 5333.4;
        break;
      }
      case "feature/sensor_sampling_length_index":
        c.sensor.samplingLengthIndex = Number(value);
        break;
      case "feature/sensor_feature_enable": {
        const mask = Number(value);
        c.sensor.featureEnable.mask = mask;
        c.sensor.featureEnable.flags = Object.fromEntries(
          FEATURE_ENABLE_BITS.map((b) => [b.key, (mask & b.mask) !== 0]),
        );
        break;
      }
      case "feature/current_timestamp_clock":
        c.clocks.feature = value;
        break;
      case "raw/current_timestamp_clock":
        c.clocks.raw = value;
        break;
      case "sound/current_timestamp_clock":
        c.clocks.sound = value;
        break;
    }
    sensor.configVersion += 1;
  }

  buildTelemetry(sensor: MockSensorState): SensorTelemetry {
    const nowMs = Date.now();
    const nowIso = new Date(nowMs).toISOString();
    const latestValues = sensor.online ? synthLatestFeatures(sensor.model, nowMs) : {};
    const { attributes, capabilities } = buildAttributes(sensor);

    if (sensor.online && sensor.config.schedule.mode !== "off") {
      // Gently refresh automatic raw batch every ~6s
      const elapsed = sensor.rawBatch ? nowMs - Date.parse(sensor.rawBatch.at) : 99999;
      if (elapsed > 6000) {
        sensor.rawBatchSeq += 1;
        sensor.rawBatch = synthRawBatch(
          sensor.rawBatchSeq,
          sensor.config.sensor.samplingFrequencyHz ?? 5333.4,
          sensor.config.schedule.rawBatchSamples ?? 1024,
          "automatic",
        );
      }
    }

    const mode = sensor.config.schedule.mode ?? "alternating";
    const route = !sensor.online
      ? "none"
      : mode === "off"
        ? "none"
        : mode === "alternating"
          ? ["feature", "raw", "sound"][Math.floor(nowMs / 5000) % 3]!
          : mode;

    const rawStatus = sensor.rawBatch
      ? {
          activeId: sensor.rawBatch.id,
          id: sensor.rawBatch.id,
          source: sensor.rawBatch.source === "manual" ? 2 : 1,
          expectedSamples: sensor.rawBatch.expectedSamples,
          publishedSamples: sensor.rawBatch.expectedSamples,
          samplingRateMillihz: Math.round(sensor.rawBatch.sampleRate * 1000),
          packets: sensor.rawBatch.quality.packets ?? 16,
          sequenceGaps: 0,
          crcErrors: 0,
          ignoredBytes: 0,
          frameErrors: 0,
          elapsedMs: sensor.rawBatch.quality.elapsedMs ?? 205,
          error: 0,
        }
      : null;

    const soundStatus = sensor.soundBatch
      ? {
          activeId: sensor.soundBatch.id,
          id: sensor.soundBatch.id,
          source: sensor.soundBatch.source === "manual" ? 2 : 1,
          expectedSamples: 4096,
          publishedSamples: 4096,
          samplingRateMillihz: 16_000_000,
          packets: 64,
          sequenceGaps: 0,
          crcErrors: 0,
          ignoredBytes: 0,
          frameErrors: 0,
          elapsedMs: 268,
          error: 0,
        }
      : null;

    return {
      sensorId: sensor.id,
      name: sensor.name,
      port: sensor.port,
      source: "mock",
      model: sensor.model,
      online: sensor.online,
      revision: sensor.revision,
      receivedAt: nowIso,
      validForMs: 15000,
      deviceGeneration: sensor.deviceGeneration,
      baudRate: sensor.online ? sensor.config.sensor.baudrate : null,
      sampleRate: sensor.online ? sensor.config.sensor.samplingFrequencyHz : null,
      error: sensor.online
        ? null
        : { code: "sensor_offline", message: "传感器未接入或无应答（RS485-2 空闲）" },
      controlAttributeError: null,
      configurationBusy: false,
      acquisition: {
        observedAt: nowIso,
        connection: sensor.online ? "ready" : "backoff",
        route,
        busy: false,
        manualActive: false,
        manualPending: false,
        idleReason: sensor.online ? (mode === "off" ? "off" : "none") : "offline",
        requestedMode: mode,
        appliedMode: sensor.online ? mode : "none",
        configVersion: sensor.configVersion,
        appliedConfigVersion: sensor.configVersion,
        configPending: false,
        featureValid: sensor.online,
      },
      featureMeta: {
        at: sensor.online ? nowIso : "",
        sampleAgeMs: sensor.online ? 120 : null,
        fresh: sensor.online,
        busy: false,
      },
      mapping: {
        parent: sensor.online ? "/sys/devices/platform/serial0/serial0-0" : null,
        featureDevice: sensor.online ? "/sys/bus/iio/devices/iio:device0" : null,
        rawDevice: sensor.online ? "/sys/bus/iio/devices/iio:device1" : null,
        soundDevice: sensor.online ? "/sys/bus/iio/devices/iio:device2" : null,
        featureName: "ssf_mems_xyzs",
        rawName: "ssf_mems_xyzs_raw",
        soundName: "ssf_mems_xyzs_sound",
      },
      attributes,
      attributeCapabilities: capabilities,
      configuration: structuredClone(sensor.config),
      latestValues,
      features: [],
      rawInfo: {
        supported: true,
        status: rawStatus,
        manualStatus: null,
        busy: false,
        streaming: sensor.online && (mode === "raw" || (mode === "alternating" && Boolean(sensor.config.schedule.routes.raw.alternatingEnabled))),
        streamError: null,
        waitingCleanup: false,
        cleanupRequired: false,
        history: rawStatus
          ? {
              firstSequence: String(Math.max(1, sensor.rawBatchSeq - 2)),
              lastSequence: String(sensor.rawBatchSeq),
              entries: [
                { ...rawStatus, sequence: String(sensor.rawBatchSeq) },
                ...(sensor.rawBatchSeq > 1
                  ? [{ ...rawStatus, id: `raw-batch-${sensor.rawBatchSeq - 1}`, sequence: String(sensor.rawBatchSeq - 1) }]
                  : []),
              ],
            }
          : null,
      },
      soundInfo: {
        supported: sensor.model === "xyzs",
        status: soundStatus,
        manualStatus: null,
        busy: false,
        streaming: sensor.online && (mode === "sound" || (mode === "alternating" && Boolean(sensor.config.schedule.routes.sound.alternatingEnabled))),
        streamError: null,
        waitingCleanup: false,
        cleanupRequired: false,
        history: soundStatus
          ? {
              firstSequence: "1",
              lastSequence: String(sensor.soundBatchSeq),
              entries: [{ ...soundStatus, sequence: String(sensor.soundBatchSeq) }],
            }
          : null,
      },
      rawBatch: sensor.online ? sensor.rawBatch : null,
      soundBatch: sensor.online ? sensor.soundBatch : null,
      serviceCapabilities: SERVICE_CAPS,
      deviceCapabilities: sensor.online ? ONLINE_CAPS : OFFLINE_CAPS,
    };
  }

  buildSnapshot(): AppSnapshot {
    const nowIso = new Date().toISOString();
    const sensors: SensorSummary[] = this.sensors.map((sensor) => {
      const t = this.buildTelemetry(sensor);
      const binding = this.bindings[sensor.id];
      const accelMax = t.online
        ? Math.max(
            t.latestValues.accel_x_rms?.value ?? 0,
            t.latestValues.accel_y_rms?.value ?? 0,
            t.latestValues.accel_z_rms?.value ?? 0,
          )
        : null;
      const velMax = t.online
        ? Math.max(
            t.latestValues.velocity_x_rms?.value ?? 0,
            t.latestValues.velocity_y_rms?.value ?? 0,
            t.latestValues.velocity_z_rms?.value ?? 0,
          )
        : null;
      return {
        id: sensor.id,
        name: sensor.name,
        port: sensor.port,
        model: sensor.model,
        revision: sensor.revision,
        deviceGeneration: sensor.deviceGeneration,
        receivedAt: nowIso,
        validForMs: 15000,
        online: sensor.online,
        machineId: binding?.machineId ?? "",
        point: binding?.point ?? "",
        baudRate: t.baudRate,
        sampleRate: t.sampleRate,
        error: t.error,
        acquisition: t.acquisition,
        configurationBusy: false,
        deviceCapabilities: t.deviceCapabilities,
        temperatureC: t.latestValues.temp?.value ?? null,
        accelRmsMax: accelMax,
        velocityRmsMax: velMax,
        soundRmsDb: t.latestValues.count0_sound_rms_db?.value ?? null,
        featureFresh: t.featureMeta.fresh,
        featureAt: t.featureMeta.at,
        featureAgeMs: t.featureMeta.sampleAgeMs,
        rawStreaming: t.rawInfo.streaming,
        rawBusy: false,
        rawBatchAt: t.rawBatch?.at ?? "",
        rawBatchSamples: t.rawBatch?.expectedSamples ?? null,
        rawStatus: t.rawInfo.status,
        rawStreamError: null,
        soundStreaming: t.soundInfo.streaming,
        soundBusy: false,
        soundBatchAt: t.soundBatch?.at ?? "",
        soundStatus: t.soundInfo.status,
        soundStreamError: null,
        vibrationEvaluations: this.evaluationsFor(sensor.id, t.latestValues),
      };
    });

    return {
      updatedAt: nowIso,
      serviceCapabilities: SERVICE_CAPS,
      sensors,
      machines: structuredClone(this.machines),
      alarms: structuredClone(this.alarms),
      operations: structuredClone(this.operations),
    };
  }
}

const state = new MockBackendState();

export const mockClient: EdgeClient = {
  isMock: true,

  async snapshot() {
    return state.buildSnapshot();
  },

  async telemetry(sensorId) {
    const sensor = state.sensors.find((s) => s.id === sensorId);
    if (!sensor) throw new Error("传感器不存在");
    return state.buildTelemetry(sensor);
  },

  async submitIioOperation(sensorId, payload) {
    const sensor = state.sensors.find((s) => s.id === sensorId);
    if (!sensor) throw new Error("传感器不存在");
    if (!sensor.online) throw new Error("传感器离线，无法执行设备操作");
    const opId = `mock-op-${state.opSeq++}`;
    const nowIso = new Date().toISOString();
    const readback: Record<string, { value: string; at: string }> = {};
    let batchId: string | undefined;
    let message = "已完成";
    let kind = "configuration";
    let key = "configuration";
    let value = "";

    if ("settings" in payload) {
      for (const [k, v] of Object.entries(payload.settings)) {
        state.applySetting(sensor, k, v);
        readback[k] = { value: v, at: nowIso };
      }
      message = `已应用 ${Object.keys(payload.settings).length} 项配置参数并完成读回校验`;
    } else {
      key = payload.key;
      value = payload.value;
      if (key === "feature/sensor_feature_capture") {
        kind = "feature_capture";
        message = "手动单次特征采集已完成";
      } else if (key === "feature/sensor_raw_capture") {
        kind = "batch_capture";
        const count =
          value === "default" ? (sensor.config.schedule.rawBatchSamples ?? 1024) : Number(value);
        sensor.rawBatchSeq += 1;
        sensor.rawBatch = synthRawBatch(
          sensor.rawBatchSeq,
          sensor.config.sensor.samplingFrequencyHz ?? 5333.4,
          count,
          "manual",
          opId,
        );
        batchId = sensor.rawBatch.id;
        message = `手动原始振动采集完成（${count} 点）`;
      } else if (key === "feature/sensor_sound_capture") {
        kind = "batch_capture";
        sensor.soundBatchSeq += 1;
        sensor.soundBatch = synthSoundBatch(
          sensor.soundBatchSeq,
          sensor.revision,
          sensor.deviceGeneration,
          "manual",
          opId,
        );
        batchId = sensor.soundBatch.id;
        message = "手动声音单批采集完成（4096 点 @ 16 kHz）";
      } else {
        state.applySetting(sensor, key, value);
        readback[key] = { value, at: nowIso };
        message = `属性 ${key} 已写入并读回确认`;
      }
    }

    const result = state.buildTelemetry(sensor);
    const op: DeviceOperation = {
      id: opId,
      sensorId,
      kind,
      key,
      value,
      settings: "settings" in payload ? payload.settings : undefined,
      state: "succeeded",
      message,
      submittedAt: nowIso,
      clientRequestId: payload.clientRequestId,
      expectedRevision: payload.expectedRevision,
      expectedDeviceGeneration: payload.expectedDeviceGeneration,
      batchId,
      report: {
        route: key.startsWith("sound/") || key.includes("sound_capture")
          ? "sound"
          : key.startsWith("raw/") || key.includes("raw_capture")
            ? "raw"
            : "feature",
        kind,
        phase: "completed",
        startedAt: nowIso,
        finishedAt: nowIso,
        cleanupRequired: false,
        error: null,
        cleanupErrors: [],
        readback: Object.keys(readback).length ? readback : undefined,
      },
      result,
    };
    state.deviceOps.set(opId, op);
    state.operations.unshift({
      id: `audit-${Date.now()}`,
      at: nowIso,
      message: `demo · ${sensorId} ${key} · ${message}`,
      actor: "demo",
      operationId: opId,
      sensorId,
      state: "succeeded",
      readback: Object.keys(readback).length ? readback : undefined,
    });
    return op;
  },

  async getIioOperation(_sensorId, operationId) {
    const op = state.deviceOps.get(operationId);
    if (!op) throw new Error("操作记录不存在");
    return op;
  },

  async healthLive(): Promise<HealthLive> {
    return {
      status: "alive",
      readOnly: false,
      featureCapture: true,
      rawCapture: true,
      soundCapture: true,
      configuration: true,
      historyStorage: true,
    };
  },

  async healthReady(): Promise<HealthReady> {
    const readySensors = state.sensors.filter((s) => s.online).length;
    return {
      status: readySensors === state.sensors.length ? "ready" : "degraded",
      readySensors,
      acquiringSensors: readySensors,
      configuredSensors: state.sensors.length,
      readOnly: false,
      featureCapture: true,
      rawCapture: true,
      soundCapture: true,
      configuration: true,
      historyStorage: true,
      httpStatus: readySensors === state.sensors.length ? 200 : 503,
    };
  },

  async monitoringState(): Promise<MonitoringState> {
    const s1 = state.sensors[0]!;
    const latest = synthLatestFeatures(s1.model, Date.now());
    return {
      machines: structuredClone(state.machines),
      bindings: structuredClone(state.bindings),
      work: structuredClone(state.work),
      evaluations: {
        "sensor-1": state.evaluationsFor("sensor-1", latest),
      },
      writeProtected: false,
    };
  },

  async saveMachine(machine) {
    const id = machine.id || `machine-${Date.now()}`;
    const idx = state.machines.findIndex((m) => m.id === id);
    const next: Machine = {
      id,
      name: machine.name,
      kind: machine.kind,
      location: machine.location || "",
      ratedPowerKw: machine.ratedPowerKw ?? 0,
      ratedRpm: machine.ratedRpm ?? 0,
    };
    if (idx >= 0) state.machines[idx] = next;
    else state.machines.push(next);
    state.operations.unshift({
      id: `audit-${Date.now()}`,
      at: new Date().toISOString(),
      message: `demo · 保存机器 ${next.name}`,
      actor: "demo",
    });
    return state.buildSnapshot();
  },

  async saveBinding(binding) {
    if (!binding.machineId) {
      delete state.bindings[binding.sensorId];
    } else {
      state.bindings[binding.sensorId] = { ...binding, atUs: Date.now() * 1000 };
    }
    state.operations.unshift({
      id: `audit-${Date.now()}`,
      at: new Date().toISOString(),
      message: `demo · 更新测点绑定 ${binding.sensorId}`,
      actor: "demo",
    });
    return state.buildSnapshot();
  },

  async recordWork(work) {
    const nowUs = Date.now() * 1000;
    state.work.push({
      id: `work-${Date.now()}`,
      machineId: work.machineId,
      kind: work.kind,
      rpm: work.kind === "steady" ? work.rpm ?? 1480 : 0,
      loadPercent: work.loadPercent,
      note: work.note ?? "",
      actor: "demo",
      at: new Date().toISOString(),
      atUs: nowUs,
    });
    state.operations.unshift({
      id: `audit-${Date.now()}`,
      at: new Date().toISOString(),
      message: `demo · 登记工况 ${work.machineId} (${work.kind})`,
      actor: "demo",
    });
    return state.buildSnapshot();
  },

  async acknowledgeAlarm(alarmId, note) {
    const alarm = state.alarms.find((a) => a.id === alarmId);
    if (alarm) {
      alarm.acknowledged = true;
      alarm.confirmedBy = "demo";
      alarm.confirmedAtUs = Date.now() * 1000;
      alarm.note = note;
      state.operations.unshift({
        id: `audit-${Date.now()}`,
        at: new Date().toISOString(),
        message: `demo · 确认告警 ${alarmId}`,
        actor: "demo",
      });
    }
    return state.buildSnapshot();
  },

  async historyStatus(): Promise<HistoryStatus> {
    const nowUs = Date.now() * 1000;
    return {
      enabled: true,
      directory: "/data/edgesense/replay",
      exportDirectory: "/data/edgesense/exports",
      retentionSeconds: 30 * 86400,
      backupSupported: true,
      space: {
        databaseBytes: 184 * 1024 * 1024,
        walBytes: 6 * 1024 * 1024,
        reusableBytes: 12 * 1024 * 1024,
        freeBytes: 860 * 1024 * 1024 * 1024,
      },
      batchState: {
        initialized: true,
        acceptsCreatedAtFromUs: nowUs - 86_400_000_000,
        recordTimeFromUs: nowUs - 7_200_000_000,
        storedReceipts: 2480,
      },
      ledger: {
        enqueuedBatches: 2480,
        committedBatches: 2480,
        replayedBatches: 0,
        insertedRecords: 74_280,
        duplicateRecords: 0,
        busyRetries: 0,
        droppedBatches: 0,
        failedBatches: 0,
        queuedBatches: 0,
        queuedBytes: 0,
        maintenanceRuns: state.maintenanceRuns,
        recordsDeleted: 0,
        eventsDeleted: 0,
        receiptsDeleted: 0,
        lastError: null,
      },
    };
  },

  async historySeries(sensorId): Promise<HistorySeries[]> {
    const nowUs = Date.now() * 1000;
    const startUs = nowUs - 3_600_000_000;
    const all: HistorySeries[] = [
      { sensorId: "sensor-1", dataType: "temp", unit: "°C", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "velocity_x_rms", unit: "mm/s", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "accel_x_rms", unit: "m/s²", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "count0_sound_rms_db", unit: "dB", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "vibration_iio_block", unit: "m/s²", startUs, endUs: nowUs, records: 120, blocks: 120, encoding: "i16_interleaved" },
      { sensorId: "sensor-1", dataType: "raw_sound_iio", unit: "count", startUs, endUs: nowUs, records: 40, blocks: 40, encoding: "i32_mono" },
    ];
    return sensorId ? all.filter((s) => s.sensorId === sensorId) : all;
  },

  async historyPlot(query, _expectedIntervalUs, buckets = 160): Promise<HistoryPlot> {
    const count = Math.min(buckets, 180);
    const step = (query.endUs - query.startUs) / count;
    const isTemp = query.dataType === "temp";
    const isSound = query.dataType.includes("sound");
    const base = isTemp ? 34.5 : isSound ? 62 : 2.1;
    const amp = isTemp ? 0.9 : isSound ? 2.4 : 0.35;

    const bucketItems = Array.from({ length: count }, (_, i) => {
      const startUs = Math.round(query.startUs + i * step);
      const endUs = Math.round(startUs + step);
      const mid = Math.round((startUs + endUs) / 2);
      const v = base + Math.sin(i / 9) * amp;
      return {
        startUs,
        endUs,
        minimum: { timestampUs: startUs, value: Number((v - amp * 0.25).toFixed(3)) },
        maximum: { timestampUs: mid, value: Number((v + amp * 0.25).toFixed(3)) },
        hasInvalidSamples: false,
      };
    });

    return {
      recordsScanned: count * 2,
      samplesVisited: count * 4,
      estimatedSampleTimes: false,
      gaps: [],
      channels: [
        {
          channel: query.dataType === "vibration_iio_block" ? "x" : "value",
          unit: query.unit,
          buckets: bucketItems,
        },
      ],
    };
  },

  async historyRecords(query): Promise<HistoryPage<HistoryRecord>> {
    const isBlock =
      query.dataType === "vibration_iio_block" ||
      query.dataType === "raw_sound_iio" ||
      query.dataType === "vibration_waveform" ||
      query.dataType === "sound_waveform";
    const count = Math.min(query.limit ?? 20, 12);
    const step = Math.max(1_000_000, Math.floor((query.endUs - query.startUs) / Math.max(1, count)));
    const items: HistoryRecord[] = Array.from({ length: count }, (_, i) => {
      const ts = query.endUs - (i + 1) * step;
      if (isBlock) {
        const isSound = query.dataType?.includes("sound");
        return {
          id: `rec-block-${i + 1}`,
          sensorId: query.sensorId || "sensor-1",
          dataType: query.dataType || "vibration_iio_block",
          unit: isSound ? "count" : "m/s²",
          timestampUs: ts,
          durationUs: isSound ? 256_000 : 192_000,
          quality: 0,
          kind: "block",
          sampleRateHz: isSound ? 16000 : 5333.4,
          encoding: isSound ? "i32_mono" : "i16_interleaved",
          source: "collector",
          batchId: `batch-${i + 1}`,
          blockBytes: isSound ? 16384 : 6144,
          sampleCount: isSound ? 4096 : 1024,
          channelCount: isSound ? 1 : 3,
        };
      }
      return {
        id: `rec-scalar-${i + 1}`,
        sensorId: query.sensorId || "sensor-1",
        dataType: query.dataType || "temp",
        unit: query.unit || "°C",
        timestampUs: ts,
        durationUs: 0,
        quality: 0,
        kind: "scalar",
        sampleRateHz: null,
        encoding: null,
        source: "collector",
        batchId: `batch-f-${i + 1}`,
        blockBytes: 0,
        value: Number((34.5 + Math.sin(i / 2) * 0.4).toFixed(2)),
      };
    });
    return { hasMore: false, nextCursor: null, items };
  },

  async historyBatch(row): Promise<HistoryRecord> {
    const isSound = row.dataType.includes("sound");
    if (isSound) {
      const batch = synthSoundBatch(99, "cfg-a19f02", "gen-0001", "automatic");
      return {
        ...row,
        sampleRateHz: 16000,
        sampleCount: 4096,
        channelCount: 1,
        channels: [{ name: "sound", scale: 1, offset: 0, unit: "count" }],
        samples: batch.samples,
      };
    }
    const raw = synthRawBatch(99, 5333.4, 1024, "automatic");
    const scale = 0.001;
    return {
      ...row,
      sampleRateHz: 5333.4,
      sampleCount: 1024,
      channelCount: 3,
      channels: [
        { name: "x", scale, offset: 0, unit: "m/s²" },
        { name: "y", scale, offset: 0, unit: "m/s²" },
        { name: "z", scale, offset: 0, unit: "m/s²" },
      ],
      samples: raw.axes.x.map((_, i) => [
        Math.round(raw.axes.x[i]! / scale),
        Math.round(raw.axes.y[i]! / scale),
        Math.round(raw.axes.z[i]! / scale),
      ]),
    };
  },

  async historyOverview(query): Promise<HistoryOverview> {
    const seriesList = await this.historySeries(query.sensorId);
    return {
      startUs: query.startUs,
      endUs: query.endUs,
      coverage: 0.992,
      anomalyCount: 1,
      anomalyDurationUs: 300_000_000,
      series: seriesList.map((s) => ({
        sensorId: s.sensorId,
        dataType: s.dataType,
        unit: s.unit,
        coverage: 0.992,
        anomalyCount: s.dataType === "velocity_x_rms" ? 1 : 0,
        anomalyDurationUs: s.dataType === "velocity_x_rms" ? 300_000_000 : 0,
        trend: [],
      })),
    };
  },

  async historyEvents(query): Promise<ReplayEventsPage> {
    const items = state.replayEvents.filter((ev) => {
      if (query.sensorId && ev.sensorId !== query.sensorId) return false;
      if (query.lifecycle === "active" && ev.revoked) return false;
      if (query.lifecycle === "revoked" && !ev.revoked) return false;
      return true;
    });
    const active = state.replayEvents.filter((e) => !e.revoked);
    return {
      hasMore: false,
      nextCursor: null,
      summary: {
        total: state.replayEvents.length,
        active: active.length,
        revoked: state.replayEvents.length - active.length,
        confirmed: active.filter((e) => e.confirmed).length,
        unconfirmed: active.filter((e) => !e.confirmed).length,
        activeRiskCount: active.filter((e) => e.assessment === "warning" || e.assessment === "abnormal").length,
        activeRiskDurationUs: active.reduce((acc, e) => acc + Math.max(0, e.endUs - e.startUs), 0),
      },
      items: structuredClone(items),
    };
  },

  async createHistoryEvent(payload: CreateReplayEventPayload) {
    const event: ReplayEvent = {
      id: payload.id,
      sensorId: payload.sensorId,
      dataType: payload.dataType || "",
      startUs: payload.startUs,
      endUs: payload.endUs,
      assessment: payload.assessment,
      severity: payload.severity,
      eventType: payload.eventType,
      description: payload.description || "",
      source: payload.source,
      modelVersion: "",
      confidence: null,
      revision: 1,
      previousRevision: 0,
      action: "created",
      revoked: false,
      confirmed: false,
      confirmedAtUs: null,
      confirmedBy: "",
      note: "",
      operation: {
        requestId: payload.requestId,
        timestampUs: Date.now() * 1000,
        actor: payload.actor,
        reason: payload.reason,
      },
    };
    state.replayEvents.unshift(event);
    return { duplicate: false, event };
  },

  async reviseHistoryEvent(eventId: string, payload: ReviseReplayEventPayload) {
    const ev = state.replayEvents.find((e) => e.id === eventId);
    if (!ev) throw new Error("事件不存在");
    if (ev.revision !== payload.expectedRevision) throw new Error("事件版本冲突，请刷新后重试");
    ev.previousRevision = ev.revision;
    ev.revision += 1;
    ev.sensorId = payload.sensorId;
    ev.dataType = payload.dataType || "";
    ev.startUs = payload.startUs;
    ev.endUs = payload.endUs;
    ev.assessment = payload.assessment;
    ev.severity = payload.severity;
    ev.eventType = payload.eventType;
    ev.description = payload.description || "";
    ev.source = payload.source;
    ev.action = "revised";
    ev.operation = {
      requestId: payload.requestId,
      timestampUs: Date.now() * 1000,
      actor: payload.actor,
      reason: payload.reason,
    };
    return { duplicate: false, event: structuredClone(ev) };
  },

  async confirmHistoryEvent(eventId, payload) {
    const ev = state.replayEvents.find((e) => e.id === eventId);
    if (!ev) throw new Error("事件不存在");
    ev.revision += 1;
    ev.confirmed = payload.confirmed;
    ev.confirmedBy = payload.actor;
    ev.confirmedAtUs = Date.now() * 1000;
    if (payload.note) ev.note = payload.note;
    ev.action = "confirmation";
    return { duplicate: false, event: structuredClone(ev) };
  },

  async noteHistoryEvent(eventId, payload) {
    const ev = state.replayEvents.find((e) => e.id === eventId);
    if (!ev) throw new Error("事件不存在");
    ev.revision += 1;
    ev.note = payload.note;
    ev.action = "note";
    return { duplicate: false, event: structuredClone(ev) };
  },

  async revokeHistoryEvent(eventId) {
    const ev = state.replayEvents.find((e) => e.id === eventId);
    if (!ev) throw new Error("事件不存在");
    ev.revision += 1;
    ev.revoked = true;
    ev.action = "revoked";
    return { duplicate: false, event: structuredClone(ev) };
  },

  async historyEventEvidence(eventId, limit = 50) {
    const ev = state.replayEvents.find((e) => e.id === eventId);
    const nowUs = Date.now() * 1000;
    return this.historyRecords({
      sensorId: ev?.sensorId || "sensor-1",
      dataType: ev?.dataType || "velocity_x_rms",
      startUs: ev?.startUs ?? nowUs - 600_000_000,
      endUs: ev?.endUs ?? nowUs,
      limit,
    });
  },

  async maintainHistory(): Promise<MaintainResult> {
    state.maintenanceRuns += 1;
    return {
      recordsDeleted: 0,
      eventsDeleted: 0,
      receiptsDeleted: 12,
      checkpointBusy: false,
      cleanupComplete: true,
      cleanupMessage: "WAL 检查点与过期回执清理完成",
    };
  },

  async exportHistorySlice(payload): Promise<SliceResult> {
    return {
      outputFile: `/data/edgesense/exports/${payload.fileName}`,
      sliceDatabaseId: `slice-${Date.now()}`,
      recordsExported: 420,
      eventsExported: payload.includeEvents ? 1 : 0,
      fileBytes: 512 * 1024,
    };
  },

  async createHistoryBackup(name): Promise<BackupResult> {
    return {
      directory: `/data/edgesense/exports/${name}`,
      backupId: `bkp-${Date.now()}`,
      sha256: "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
      bytes: 184 * 1024 * 1024,
      records: 74_280,
      effectiveEvents: state.replayEvents.filter((e) => !e.revoked).length,
      verified: true,
      elapsedMs: 412,
    };
  },
};
