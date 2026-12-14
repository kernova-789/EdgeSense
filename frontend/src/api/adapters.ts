import type {
  AlarmRecord, AppSnapshot, AuditOperation, Machine, SensorSummary, VibrationEvaluation,
} from "./types";
import type { SensorModel } from "../telemetry/iio";
import {
  validRawBatch,
  validSoundBatch,
  type AcquisitionState,
  type ApiErrorInfo,
  type AttributeCapability,
  type CapabilityState,
  type DeviceCapabilities,
  type DeviceOperation,
  type IioValue,
  type LatestValue,
  type RawBatch,
  type SensorTelemetry,
  type ServiceCapabilities,
  type SoundBatch,
  type StructuredConfiguration,
  type WaveformChannelInfo,
  type WaveformHistory,
  type WaveformStatus,
} from "../telemetry/types";
import { validateTelemetry } from "../telemetry/validation";

export const isRecord = (v: unknown): v is Record<string, unknown> =>
  !!v && typeof v === "object" && !Array.isArray(v);

const asString = (v: unknown, fallback = ""): string =>
  typeof v === "string" ? v : fallback;

const asNullableNumber = (v: unknown): number | null =>
  typeof v === "number" && Number.isFinite(v) ? v : null;

const asNumber = (v: unknown, fallback = 0): number =>
  typeof v === "number" && Number.isFinite(v) ? v : fallback;

const asBool = (v: unknown, fallback = false): boolean =>
  typeof v === "boolean" ? v : fallback;

function adaptError(raw: unknown): ApiErrorInfo | null {
  if (!isRecord(raw) || typeof raw.code !== "string") return null;
  return {
    code: raw.code,
    message: asString(raw.message, raw.code),
    ...(typeof raw.errno === "number" ? { errno: raw.errno } : {}),
  };
}

function adaptCapability(raw: unknown): CapabilityState {
  if (!isRecord(raw)) return { supported: false, available: false, reason: "" };
  return {
    supported: asBool(raw.supported),
    available: asBool(raw.available),
    reason: asString(raw.reason),
  };
}

function adaptServiceCapabilities(raw: unknown): ServiceCapabilities {
  const obj = isRecord(raw) ? raw : {};
  return {
    readOnly: asBool(obj.readOnly, true),
    featureObservation: asBool(obj.featureObservation, true),
    featureCapture: asBool(obj.featureCapture),
    rawCapture: asBool(obj.rawCapture),
    soundCapture: asBool(obj.soundCapture),
    configuration: asBool(obj.configuration),
    historyStorage: asBool(obj.historyStorage),
    firmwareUpdate: asBool(obj.firmwareUpdate),
    assetManagement: asBool(obj.assetManagement),
    alarmAcknowledgement: asBool(obj.alarmAcknowledgement),
    aiTraining: asBool(obj.aiTraining),
  };
}

function adaptDeviceCapabilities(raw: unknown): DeviceCapabilities {
  const obj = isRecord(raw) ? raw : {};
  return {
    featureObservation: adaptCapability(obj.featureObservation),
    featureCapture: adaptCapability(obj.featureCapture),
    rawCapture: adaptCapability(obj.rawCapture),
    soundCapture: adaptCapability(obj.soundCapture),
    configuration: adaptCapability(obj.configuration),
    firmwareUpdate: adaptCapability(obj.firmwareUpdate),
  };
}

function adaptAcquisition(raw: unknown): AcquisitionState | null {
  if (!isRecord(raw)) return null;
  return {
    observedAt: asString(raw.observedAt),
    connection: asString(raw.connection, "unknown"),
    route: asString(raw.route, "none"),
    busy: asBool(raw.busy),
    manualActive: asBool(raw.manualActive),
    manualPending: asBool(raw.manualPending),
    idleReason: asString(raw.idleReason, "none"),
    requestedMode: asString(raw.requestedMode, "none"),
    appliedMode: asString(raw.appliedMode, "none"),
    configVersion: asNumber(raw.configVersion, 0),
    appliedConfigVersion: asNumber(raw.appliedConfigVersion, 0),
    configPending: asBool(raw.configPending),
    featureValid: asBool(raw.featureValid),
  };
}

function adaptWaveformStatus(raw: unknown): WaveformStatus | null {
  if (!isRecord(raw)) return null;
  return {
    ...(typeof raw.activeId === "string" ? { activeId: raw.activeId } : {}),
    id: asString(raw.id, "0"),
    source: asNumber(raw.source, 0),
    expectedSamples: asNumber(raw.expectedSamples, 0),
    publishedSamples: asNumber(raw.publishedSamples, 0),
    samplingRateMillihz: asNumber(raw.samplingRateMillihz, 0),
    packets: asNumber(raw.packets, 0),
    sequenceGaps: asNumber(raw.sequenceGaps, 0),
    crcErrors: asNumber(raw.crcErrors, 0),
    ignoredBytes: asNumber(raw.ignoredBytes, 0),
    frameErrors: asNumber(raw.frameErrors, 0),
    elapsedMs: asNumber(raw.elapsedMs, 0),
    error: asNumber(raw.error, 0),
  };
}

function adaptWaveformHistory(raw: unknown): WaveformHistory | null {
  if (!isRecord(raw) || !Array.isArray(raw.entries)) return null;
  return {
    firstSequence: asString(raw.firstSequence, "0"),
    lastSequence: asString(raw.lastSequence, "0"),
    entries: raw.entries.flatMap((entry) => {
      const status = adaptWaveformStatus(entry);
      if (!status || !isRecord(entry)) return [];
      return [{ ...status, sequence: asString(entry.sequence, "0") }];
    }),
  };
}

function adaptWaveformChannelInfo(raw: unknown): WaveformChannelInfo {
  const obj = isRecord(raw) ? raw : {};
  return {
    supported: asBool(obj.supported),
    status: adaptWaveformStatus(obj.status),
    manualStatus: adaptWaveformStatus(obj.manualStatus),
    busy: asBool(obj.busy),
    streaming: asBool(obj.streaming),
    streamError: adaptError(obj.streamError),
    waitingCleanup: asBool(obj.waitingCleanup),
    cleanupRequired: asBool(obj.cleanupRequired),
    history: adaptWaveformHistory(obj.history),
  };
}

// 两种波形先核对批次完整性，再分配三轴数组或检查声音采样值。
function completeBatch(raw: Record<string, unknown>, count: number) {
  const q = isRecord(raw.quality) ? raw.quality : {};
  const expectedSamples = asNumber(raw.expectedSamples);
  const publishedSamples = asNumber(q.publishedSamples, count);
  const driverError = asNumber(q.error);
  const frameErrors = asNumber(q.frameErrors);
  const quality = {
    packets: asNumber(q.packets),
    sequenceGaps: asNumber(q.sequenceGaps),
    crcErrors: asNumber(q.crcErrors),
    ignoredBytes: asNumber(q.ignoredBytes),
    bufferDrops: 0,
  };
  if (!count || count !== expectedSamples || publishedSamples !== count ||
      driverError || frameErrors || quality.sequenceGaps || quality.crcErrors || quality.ignoredBytes) {
    return null;
  }
  const metadata = {
    id: asString(raw.id),
    source: raw.source === "manual" ? "manual" : "automatic",
    operationId: asString(raw.operationId),
    at: asString(raw.at),
    sourceClock: asString(raw.sourceClock),
    expectedSamples,
    complete: true,
  } as const;
  return { metadata, quality, frameErrors, elapsedMs: asNumber(q.elapsedMs), driverError, publishedSamples };
}

export function adaptRawBatch(raw: unknown): RawBatch | null {
  if (!isRecord(raw) || !Array.isArray(raw.samples)) return null;
  const samples = raw.samples;
  const info = completeBatch(raw, samples.length);
  if (!info) return null;
  const scales = isRecord(raw.scales) ? raw.scales : null;
  const sx = scales ? asNullableNumber(scales.x) : null;
  const sy = scales ? asNullableNumber(scales.y) : null;
  const sz = scales ? asNullableNumber(scales.z) : null;
  if (sx === null || sy === null || sz === null) return null;

  const x: number[] = new Array(samples.length);
  const y: number[] = new Array(samples.length);
  const z: number[] = new Array(samples.length);
  for (let i = 0; i < samples.length; i += 1) {
    const frame = samples[i];
    if (!Array.isArray(frame) || frame.length < 3) return null;
    const cx = Number(frame[0]);
    const cy = Number(frame[1]);
    const cz = Number(frame[2]);
    if (!Number.isFinite(cx) || !Number.isFinite(cy) || !Number.isFinite(cz)) return null;
    x[i] = cx * sx;
    y[i] = cy * sy;
    z[i] = cz * sz;
  }

  const batch: RawBatch = {
    ...info.metadata,
    sampleRate: asNumber(raw.sampleRate),
    unit: "m/s²",
    axes: { x, y, z },
    quality: {
      ...info.quality,
      elapsedMs: info.elapsedMs,
      frameErrors: info.frameErrors,
      drainSequenceGaps: 0,
      drainCrcErrors: 0,
    },
  };
  return validRawBatch(batch) ? batch : null;
}

export function adaptSoundBatch(raw: unknown): SoundBatch | null {
  if (!isRecord(raw) || !Array.isArray(raw.samples)) return null;
  const info = completeBatch(raw, raw.samples.length);
  if (!info) return null;
  const candidate: SoundBatch = {
    ...info.metadata,
    revision: asString(raw.revision),
    deviceGeneration: asString(raw.deviceGeneration),
    timeBasis: "host_completed",
    sampleRate: asNumber(raw.sampleRate, 16000),
    unit: "count",
    samples: raw.samples,
    firstIioTimestampNs: asString(raw.firstIioTimestampNs),
    lastIioTimestampNs: asString(raw.lastIioTimestampNs),
    quality: {
      ...info.quality,
      driverError: info.driverError,
      receivedSamples: info.publishedSamples,
    },
  };
  return validSoundBatch(candidate) ? candidate : null;
}

function adaptVibrationEvaluations(raw: unknown): VibrationEvaluation[] {
  if (!Array.isArray(raw)) return [];
  return raw.flatMap((entry) => {
    if (!isRecord(entry) || !Array.isArray(entry.boundariesMmS) || entry.boundariesMmS.length !== 3) {
      return [];
    }
    return [
      {
        standard: asString(entry.standard),
        basis: asString(entry.basis),
        group: asString(entry.group),
        support: asString(entry.support),
        channel: asString(entry.channel),
        lowHz: asNumber(entry.lowHz),
        highHz: asNumber(entry.highHz),
        boundariesMmS: [
          asNumber(entry.boundariesMmS[0]),
          asNumber(entry.boundariesMmS[1]),
          asNumber(entry.boundariesMmS[2]),
        ],
        zone: asString(entry.zone, "?"),
        reason: asString(entry.reason),
        velocityMmS: asNullableNumber(entry.velocityMmS),
        sampleUs: asNullableNumber(entry.sampleUs),
      },
    ];
  });
}

function maxNumeric(values: Array<number | null>): number | null {
  let best: number | null = null;
  for (const v of values) {
    if (v !== null && (best === null || v > best)) best = v;
  }
  return best;
}

function sensorFields(raw: Record<string, unknown>, id: string) {
  const model: SensorModel = raw.model === "xyz" ? "xyz" : "xyzs";
  return {
    name: asString(raw.name, id),
    port: asString(raw.port, "—"),
    model,
    revision: asString(raw.revision, "1"),
    deviceGeneration: asString(raw.deviceGeneration),
    receivedAt: asString(raw.receivedAt, new Date().toISOString()),
    validForMs: asNumber(raw.validForMs, 15000),
    online: asBool(raw.online),
    baudRate: asNullableNumber(raw.baudRate),
    sampleRate: asNullableNumber(raw.sampleRate),
    error: adaptError(raw.error),
    acquisition: adaptAcquisition(raw.acquisition),
    configurationBusy: asBool(raw.configurationBusy),
    deviceCapabilities: adaptDeviceCapabilities(raw.deviceCapabilities),
  };
}

function adaptSensorSummary(raw: unknown): SensorSummary {
  if (!isRecord(raw) || typeof raw.id !== "string") {
    throw new Error("服务端返回的传感器摘要格式无效。");
  }
  const sensor = sensorFields(raw, raw.id);
  const feature = isRecord(raw.feature) ? raw.feature : {};
  const featureValues = isRecord(feature.values) ? feature.values : {};
  const val = (key: string): number | null => {
    const item = featureValues[key];
    return isRecord(item) ? asNullableNumber(item.value) : null;
  };
  const rawInfo = isRecord(raw.raw) ? raw.raw : {};
  const soundInfo = isRecord(raw.sound) ? raw.sound : {};
  const rawBatch = isRecord(rawInfo.batch) ? rawInfo.batch : null;
  const soundBatch = isRecord(soundInfo.batch) ? soundInfo.batch : null;

  return {
    id: raw.id,
    ...sensor,
    machineId: asString(raw.machineId),
    point: asString(raw.point),
    temperatureC: val("temp"),
    accelRmsMax: maxNumeric([val("accel_x_rms"), val("accel_y_rms"), val("accel_z_rms")]),
    velocityRmsMax: maxNumeric([val("velocity_x_rms"), val("velocity_y_rms"), val("velocity_z_rms")]),
    soundRmsDb: sensor.model === "xyzs" ? val("count0_sound_rms_db") : null,
    featureFresh: asBool(feature.fresh),
    featureAt: asString(feature.at),
    featureAgeMs: asNullableNumber(feature.sampleAgeMs),
    rawStreaming: asBool(rawInfo.streaming),
    rawBusy: asBool(rawInfo.busy),
    rawBatchAt: rawBatch ? asString(rawBatch.at) : "",
    rawBatchSamples: rawBatch ? asNullableNumber(rawBatch.expectedSamples) : null,
    rawStatus: adaptWaveformStatus(rawInfo.status),
    rawStreamError: adaptError(rawInfo.streamError),
    soundStreaming: asBool(soundInfo.streaming),
    soundBusy: asBool(soundInfo.busy),
    soundBatchAt: soundBatch ? asString(soundBatch.at) : "",
    soundStatus: adaptWaveformStatus(soundInfo.status),
    soundStreamError: adaptError(soundInfo.streamError),
    vibrationEvaluations: adaptVibrationEvaluations(raw.vibrationEvaluations),
  };
}

export function adaptSnapshot(raw: unknown): AppSnapshot {
  if (!isRecord(raw) || !Array.isArray(raw.sensors)) {
    throw new Error("服务端快照格式不完整。");
  }
  const machines: Machine[] = Array.isArray(raw.machines)
    ? raw.machines.filter(isRecord).map((m) => ({
        id: asString(m.id),
        name: asString(m.name),
        kind: asString(m.kind),
        location: asString(m.location),
        ...(typeof m.ratedPowerKw === "number" ? { ratedPowerKw: m.ratedPowerKw } : {}),
        ...(typeof m.ratedRpm === "number" ? { ratedRpm: m.ratedRpm } : {}),
      }))
    : [];
  const alarms: AlarmRecord[] = Array.isArray(raw.alarms)
    ? raw.alarms.filter(isRecord).map((a) => ({
        id: asString(a.id),
        ruleKey: asString(a.ruleKey),
        eventType: asString(a.eventType),
        sensorId: asString(a.sensorId),
        dataType: asString(a.dataType),
        title: asString(a.title),
        source: asString(a.source),
        detail: asString(a.detail),
        basis: asString(a.basis),
        at: asString(a.at),
        startUs: asNullableNumber(a.startUs) ?? undefined,
        endUs: asNullableNumber(a.endUs) ?? undefined,
        condition:
          a.condition === "active" || a.condition === "recovered" ? a.condition : "unknown",
        recoveredAt: typeof a.recoveredAt === "string" ? a.recoveredAt : undefined,
        acknowledged: asBool(a.acknowledged),
        confirmedBy: typeof a.confirmedBy === "string" ? a.confirmedBy : undefined,
        confirmedAtUs: asNullableNumber(a.confirmedAtUs) ?? undefined,
        note: typeof a.note === "string" ? a.note : undefined,
        severity: a.severity === "critical" ? "critical" : "warning",
      }))
    : [];
  const operations: AuditOperation[] = Array.isArray(raw.operations)
    ? raw.operations.filter(isRecord).map((op) => ({
        id: asString(op.id),
        at: asString(op.at),
        message: asString(op.message),
        actor: typeof op.actor === "string" ? op.actor : undefined,
        operationId: typeof op.operationId === "string" ? op.operationId : undefined,
        sensorId: typeof op.sensorId === "string" ? op.sensorId : undefined,
        state:
          op.state === "pending" ||
          op.state === "succeeded" ||
          op.state === "failed" ||
          op.state === "unknown"
            ? op.state
            : undefined,
        readback: isRecord(op.readback)
          ? (op.readback as AuditOperation["readback"])
          : undefined,
      }))
    : [];

  return {
    updatedAt: asString(raw.updatedAt, new Date().toISOString()),
    serviceCapabilities: adaptServiceCapabilities(raw.serviceCapabilities),
    sensors: raw.sensors.map(adaptSensorSummary),
    machines,
    alarms,
    operations,
  };
}

export function adaptTelemetry(raw: unknown): SensorTelemetry {
  if (!isRecord(raw) || typeof raw.id !== "string") {
    throw new Error("传感器遥测响应格式无效。");
  }
  const sensor = sensorFields(raw, raw.id);
  const { model } = sensor;
  const mapping = isRecord(raw.mapping) ? raw.mapping : {};
  const path = (key: string) => typeof mapping[key] === "string" ? mapping[key] : null;
  const featureRaw = isRecord(raw.feature) ? raw.feature : {};
  const featureValuesRaw = isRecord(featureRaw.values) ? featureRaw.values : {};

  const latestValues: Record<string, LatestValue> = {};
  for (const [key, item] of Object.entries(featureValuesRaw)) {
    if (!isRecord(item)) continue;
    const error = adaptError(item.error);
    latestValues[key] = {
      raw: asNullableNumber(item.raw),
      scale: asNullableNumber(item.scale),
      offset: asNullableNumber(item.offset),
      iioValue: asNullableNumber(item.iioValue),
      iioUnit: typeof item.iioUnit === "string" ? item.iioUnit : null,
      value: asNullableNumber(item.value),
      unit: typeof item.unit === "string" ? item.unit : null,
      at: asString(item.at),
      ...(error ? { error } : {}),
    };
  }

  const attributes: Record<string, IioValue> = {};
  const attributeCapabilities: Record<string, AttributeCapability> = {};
  const attrsRaw = isRecord(raw.attributes) ? raw.attributes : {};
  for (const [key, item] of Object.entries(attrsRaw)) {
    if (!isRecord(item)) continue;
    const err = adaptError(item.error);
    attributes[key] = {
      value: typeof item.value === "string" ? item.value : null,
      at: asString(item.at),
      ...(err ? { error: err.message } : {}),
    };
    const access =
      item.access === "read" || item.access === "write" || item.access === "readwrite"
        ? item.access
        : "read";
    const readPolicy =
      item.readPolicy === "periodic" ||
      item.readPolicy === "session" ||
      item.readPolicy === "slow" ||
      item.readPolicy === "never"
        ? item.readPolicy
        : "slow";
    attributeCapabilities[key] = {
      supported: asBool(item.supported),
      present: typeof item.present === "boolean" ? item.present : null,
      access,
      readPolicy,
      required: asBool(item.required),
      reason: err?.code ?? "",
    };
  }

  const rawSection = isRecord(raw.raw) ? raw.raw : {};
  const soundSection = isRecord(raw.sound) ? raw.sound : {};

  const telemetry: SensorTelemetry = {
    sensorId: raw.id,
    ...sensor,
    source: "device",
    controlAttributeError: adaptError(raw.controlAttributeError),
    featureMeta: {
      at: asString(featureRaw.at),
      sampleAgeMs: asNullableNumber(featureRaw.sampleAgeMs),
      fresh: asBool(featureRaw.fresh),
      busy: asBool(featureRaw.busy),
    },
    mapping: {
      parent: path("parent"),
      featureDevice: path("featureDevice"),
      rawDevice: path("rawDevice"),
      soundDevice: path("soundDevice"),
      featureName: `ssf_mems_${model}`,
      rawName: `ssf_mems_${model}_raw`,
      soundName: model === "xyzs" ? "ssf_mems_xyzs_sound" : "",
    },
    attributes,
    attributeCapabilities,
    configuration: isRecord(raw.configuration)
      ? (raw.configuration as unknown as StructuredConfiguration)
      : null,
    latestValues,
    features: [],
    rawInfo: adaptWaveformChannelInfo(rawSection),
    soundInfo: adaptWaveformChannelInfo(soundSection),
    rawBatch: adaptRawBatch(rawSection.batch),
    soundBatch: model === "xyzs" ? adaptSoundBatch(soundSection.batch) : null,
    serviceCapabilities: adaptServiceCapabilities(raw.serviceCapabilities),
  };

  return validateTelemetry(telemetry);
}

export function adaptOperation(raw: unknown): DeviceOperation {
  if (!isRecord(raw) || typeof raw.id !== "string") {
    throw new Error("设备操作响应格式无效。");
  }
  const op = raw as unknown as DeviceOperation;
  return raw.result
    ? { ...op, result: adaptTelemetry(raw.result) }
    : op;
}
