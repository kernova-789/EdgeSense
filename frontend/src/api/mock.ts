import type {
  AlarmRecord,
  AppSnapshot,
  AuditOperation,
  EdgeClient,
  HealthLive,
  HealthReady,
  Machine,
  MonitoringState,
  SensorBinding,
  SensorSummary,
  VibrationEvaluation,
  WorkRecord,
} from "./types";
import {
  BAUD_RATES,
  INTERVAL_RANGE_MS,
  rawBatchSamples,
  SAMPLE_RATES,
  SAMPLE_COUNTS,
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
  WaveformChannelInfo,
} from "../telemetry/types";
import { CONFIG_ROUTES } from "../telemetry/configDiff";
import { FEATURE_ENABLE_BITS } from "../utils/format";
import { mockHistory } from "./mockHistory";
import { synthLatestFeatures, synthRawBatch, synthSoundBatch } from "./mockSignals";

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
      availableModes: ["raw", "feature", "sound", "alternating", "off"],
      durationRangeMs: { ...INTERVAL_RANGE_MS },
      routes: {
        feature: { supported: true, alternatingEnabled: true, durationMs: 5000 },
        raw: { supported: true, alternatingEnabled: true, durationMs: 5000 },
        sound: { supported: true, alternatingEnabled: true, durationMs: 5000 },
      },
      rawBatchSamples: 1024,
      availableRawBatchSamples: [...rawBatchSamples("xyzs")],
    },
    poll: {
      mode: "fixed",
      availableModes: ["fixed", "adaptive"],
      effectiveIntervalMs: 1000,
      fixedIntervalMs: 1000,
      minIntervalMs: 500,
      maxIntervalMs: 5000,
      intervalRangeMs: { ...INTERVAL_RANGE_MS },
    },
    sensor: {
      baudrate: 128000,
      availableBaudrates: [...BAUD_RATES],
      samplingRateIndex: 6,
      samplingFrequencyHz: SAMPLE_RATES[6]!,
      availableSamplingRates: SAMPLE_RATES.map((frequencyHz, index) => ({ index, frequencyHz })),
      samplingLengthIndex: 0,
      availableSamplingLengths: SAMPLE_COUNTS.map((samples, index) => ({ index, samples })),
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

function streaming(sensor: MockSensorState, route: "raw" | "sound") {
  const { mode, routes } = sensor.config.schedule;
  return sensor.online && (mode === route ||
    (mode === "alternating" && routes[route].alternatingEnabled === true));
}

function currentRoute(sensor: MockSensorState, nowMs: number) {
  const { mode, routes } = sensor.config.schedule;
  if (!sensor.online || mode === "off") return "none";
  if (mode && mode !== "alternating") return mode;

  const active = CONFIG_ROUTES.filter(({ key }) => routes[key].supported && routes[key].alternatingEnabled);
  const period = active.reduce((ms, { key }) => ms + (routes[key].durationMs ?? 0), 0);
  if (!period) return "none";
  let offset = nowMs % period;
  for (const { key } of active) {
    offset -= routes[key].durationMs ?? 0;
    if (offset < 0) return key;
  }
  return "none";
}

function waveformInfo(sensor: MockSensorState, route: "raw" | "sound"): WaveformChannelInfo {
  const batch = route === "raw" ? sensor.rawBatch : sensor.soundBatch;
  const seq = route === "raw" ? sensor.rawBatchSeq : sensor.soundBatchSeq;
  const status = batch && {
    activeId: batch.id,
    id: batch.id,
    source: batch.source === "manual" ? 2 : 1,
    expectedSamples: batch.expectedSamples,
    publishedSamples: batch.expectedSamples,
    samplingRateMillihz: Math.round(batch.sampleRate * 1000),
    packets: batch.quality.packets ?? batch.expectedSamples / 64,
    sequenceGaps: batch.quality.sequenceGaps,
    crcErrors: batch.quality.crcErrors,
    ignoredBytes: batch.quality.ignoredBytes,
    frameErrors: 0,
    elapsedMs: batch.unit === "count" ? 268 : (batch.quality.elapsedMs ?? 205),
    error: 0,
  };
  const entries = status ? [{ ...status, sequence: String(seq) }] : [];
  if (status && route === "raw" && seq > 1) {
    entries.push({ ...status, id: `raw-batch-${seq - 1}`, sequence: String(seq - 1) });
  }
  return {
    supported: sensor.config.schedule.routes[route].supported,
    status,
    manualStatus: null,
    busy: false,
    streaming: streaming(sensor, route),
    streamError: null,
    waitingCleanup: false,
    cleanupRequired: false,
    history: status && {
      firstSequence: entries[entries.length - 1].sequence,
      lastSequence: String(seq),
      entries,
    },
  };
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
    ["feature/sensor_feature_capture", "", "write", "never"],
    ["feature/sensor_raw_capture", "", "write", "never"],
    ["feature/sensor_sound_capture", "", "write", "never"],
  ];

  for (const route of CONFIG_ROUTES) {
    const schedule = c.schedule.routes[route.key];
    pairs.push(
      [route.enabledKey, schedule.alternatingEnabled ? "1" : "0", "readwrite", "session"],
      [route.durationKey, String(schedule.durationMs ?? 5000), "readwrite", "session"],
      [route.clockKey, c.clocks[route.key] ?? "realtime", "readwrite", "session"],
    );
  }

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

// 演示板有 8 个物理端口。未接入的端口不产生传感器快照或离线告警。
export const demoPorts = Array.from({ length: 8 }, (_, i) => `RS485-${i + 1}`);

function demoSensor(n: number, name: string, model: SensorModel = "xyzs", online = true): MockSensorState {
  const config = makeDefaultConfig();
  if (model === "xyz") {
    config.schedule.routes.sound = { supported: false, alternatingEnabled: false, durationMs: null };
    config.schedule.availableModes = config.schedule.availableModes.filter((m) => m !== "sound");
    config.schedule.availableRawBatchSamples = [...rawBatchSamples(model)];
    config.sensor.featureEnable.supported = false;
  }
  const revision = n === 1 ? "cfg-a19f02" : `cfg-demo-${n}`;
  const deviceGeneration = online ? `gen-000${n}` : "gen-0000";
  return {
    id: `sensor-${n}`, name, port: demoPorts[n - 1], model, online, revision, deviceGeneration,
    config, configVersion: online ? 1 : 0, rawBatchSeq: 0, soundBatchSeq: 0,
    rawBatch: null, soundBatch: null,
  };
}

class MockBackendState {
  sensors: MockSensorState[];
  machines: Machine[];
  bindings: Record<string, SensorBinding>;
  work: WorkRecord[];
  alarms: AlarmRecord[];
  operations: AuditOperation[];
  deviceOps = new Map<string, DeviceOperation>();
  opSeq = 1;

  constructor() {
    this.sensors = [
      demoSensor(1, "主驱动电机轴承温振声"),
      demoSensor(2, "搅拌电机驱动端", "xyzs", false),
      demoSensor(3, "循环水泵驱动端"),
      demoSensor(4, "风机非驱动端"),
      demoSensor(5, "搅拌电机机壳", "xyz"),
      demoSensor(6, "备用风机轴承"),
    ];
    this.machines = ["离心风机主电机", "循环水泵电机", "搅拌电机", "备用风机电机"].map((name, i) => ({
      id: `machine-${i + 1}`, name: `${i + 1}# ${name}`, kind: "三相异步电动机",
      location: ["一号车间", "东侧泵房", "混合车间", "动力间"][i],
      ratedPowerKw: [75, 55, 45, 75][i], ratedRpm: 1480,
    }));
    const nowUs = Date.now() * 1000;
    this.bindings = {};
    const points = ["驱动端水平轴承座", "驱动端轴承座", "驱动端轴承座", "非驱动端轴承座", "机壳径向", "风机轴承座"];
    this.sensors.forEach((s, i) => {
      this.bindings[s.id] = {
        sensorId: s.id, machineId: `machine-${[1, 3, 2, 1, 3, 4][i]}`, point: points[i],
        nonRotating: true, verification: "磁座紧固校验合格", atUs: nowUs - 3600_000_000,
      };
    });
    this.work = this.machines.map((m, i) => ({
      id: `work-${i + 1}`, machineId: m.id, kind: i === 3 ? "stop" : "steady",
      rpm: [1480, 1470, 1478, 0][i], loadPercent: [82, 60, 75, 0][i],
      note: "", actor: "operator", at: new Date(Date.now() - 1800_000).toISOString(),
      atUs: nowUs - 1800_000_000,
    }));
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
  }

  evaluationsFor(sensorId: string, latest: Record<string, LatestValue>): VibrationEvaluation[] {
    const binding = this.bindings[sensorId];
    const work = this.work.slice().reverse().find(w => w.machineId === binding?.machineId);
    const vx = latest.velocity_x_rms?.value;
    const vy = latest.velocity_y_rms?.value;
    if (!binding?.nonRotating || !binding.verification || work?.kind !== "steady" || vx == null || vy == null) return [];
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
    sensor.configVersion += 1;
    for (const route of CONFIG_ROUTES) {
      const schedule = c.schedule.routes[route.key];
      if (key === route.enabledKey) schedule.alternatingEnabled = value === "1";
      else if (key === route.durationKey) schedule.durationMs = Number(value);
      else if (key === route.clockKey) c.clocks[route.key] = value;
      else continue;
      return;
    }
    switch (key) {
      case "feature/sensor_acquisition_mode":
        c.schedule.mode = value;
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
    }
  }

  buildTelemetry(sensor: MockSensorState): SensorTelemetry {
    const nowMs = Date.now();
    const nowIso = new Date(nowMs).toISOString();
    const latestValues = sensor.online ? synthLatestFeatures(sensor.model, nowMs, sensor.id === "sensor-3" ? 3.18 : 2.18) : {};
    const channel = demoPorts.indexOf(sensor.port);
    const hasSound = sensor.model === "xyzs";
    const caps = sensor.online ? ONLINE_CAPS : OFFLINE_CAPS;
    if (streaming(sensor, "sound") && !sensor.soundBatch) {
      sensor.soundBatch = synthSoundBatch(++sensor.soundBatchSeq, sensor.revision, sensor.deviceGeneration, "automatic");
    }
    const { attributes, capabilities } = buildAttributes(sensor);

    if (streaming(sensor, "raw")) {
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
        : { code: "sensor_offline", message: `${sensor.port} 已配置，传感器无应答` },
      controlAttributeError: null,
      configurationBusy: false,
      acquisition: {
        observedAt: nowIso,
        connection: sensor.online ? "ready" : "backoff",
        route: currentRoute(sensor, nowMs),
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
        parent: sensor.online ? `/sys/devices/platform/serial${channel}/serial${channel}-0` : null,
        featureDevice: sensor.online ? `/sys/bus/iio/devices/iio:device${channel * 3}` : null,
        rawDevice: sensor.online ? `/sys/bus/iio/devices/iio:device${channel * 3 + 1}` : null,
        soundDevice: sensor.online && hasSound ? `/sys/bus/iio/devices/iio:device${channel * 3 + 2}` : null,
        featureName: `ssf_mems_${sensor.model}`,
        rawName: `ssf_mems_${sensor.model}_raw`,
        soundName: hasSound ? "ssf_mems_xyzs_sound" : "",
      },
      attributes,
      attributeCapabilities: capabilities,
      configuration: structuredClone(sensor.config),
      latestValues,
      features: [],
      rawInfo: waveformInfo(sensor, "raw"),
      soundInfo: waveformInfo(sensor, "sound"),
      rawBatch: sensor.online ? sensor.rawBatch : null,
      soundBatch: sensor.online ? sensor.soundBatch : null,
      serviceCapabilities: SERVICE_CAPS,
      deviceCapabilities: hasSound ? caps : {
        ...caps, soundCapture: { supported: false, available: false, reason: "model_not_supported" },
      },
    };
  }

  recordChange(message: string) {
    this.operations.unshift({
      id: `audit-${Date.now()}`,
      at: new Date().toISOString(),
      message: `demo · ${message}`,
      actor: "demo",
    });
    return this.buildSnapshot();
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

// 只在演示会话中使用，刷新后还原，不向 HTTP 客户端发送配置。
export function testDemoPort(port: string, model: SensorModel, baud: number, parity: string, stopBits: number) {
  const n = demoPorts.indexOf(port) + 1;
  if (!n || state.sensors.some(s => s.port === port)) throw new Error("端口不可用");
  if (model !== (n === 8 ? "xyz" : "xyzs") || baud !== 128000 || parity !== "none" || stopBits !== 1) {
    throw new Error("未收到有效应答，请核对型号、波特率、校验和停止位。");
  }
  return n;
}

export function connectDemoPort(port: string, model: SensorModel, baud: number, parity: string, stopBits: number, name: string) {
  const n = testDemoPort(port, model, baud, parity, stopBits);
  const sensor = demoSensor(n, name || `${port} 测点`, model);
  state.sensors.push(sensor);
  return state.recordChange(`接入 ${port} · ${sensor.name}`);
}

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
    const { sensors } = state.buildSnapshot();
    return {
      machines: structuredClone(state.machines),
      bindings: structuredClone(state.bindings),
      work: structuredClone(state.work),
      evaluations: Object.fromEntries(sensors.map(s => [s.id, s.vibrationEvaluations])),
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
    return state.recordChange(`保存电机 ${next.name}`);
  },

  async saveBinding(binding) {
    if (!binding.machineId) {
      delete state.bindings[binding.sensorId];
    } else {
      state.bindings[binding.sensorId] = { ...binding, atUs: Date.now() * 1000 };
    }
    return state.recordChange(`更新测点绑定 ${binding.sensorId}`);
  },

  async recordWork(work) {
    const nowUs = Date.now() * 1000;
    if (work.kind === "replacement") {
      for (const binding of Object.values(state.bindings)) {
        if (binding.machineId === work.machineId) binding.verification = "";
      }
    }
    state.work.push({
      id: `work-${Date.now()}`,
      machineId: work.machineId,
      kind: work.kind,
      rpm: work.kind === "steady" ? work.rpm ?? 0 : 0,
      loadPercent: work.loadPercent,
      note: work.note ?? "",
      actor: "demo",
      at: new Date().toISOString(),
      atUs: nowUs,
    });
    return state.recordChange(`登记工况 ${work.machineId} (${work.kind})`);
  },

  async acknowledgeAlarm(alarmId, note) {
    const alarm = state.alarms.find((a) => a.id === alarmId);
    if (alarm) {
      alarm.acknowledged = true;
      alarm.confirmedBy = "demo";
      alarm.confirmedAtUs = Date.now() * 1000;
      alarm.note = note;
      return state.recordChange(`确认告警 ${alarmId}`);
    }
    return state.buildSnapshot();
  },

  ...mockHistory,
};
