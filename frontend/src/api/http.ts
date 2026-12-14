import {
  extractWaveformChannels,
  type AlarmRecord,
  type AppSnapshot,
  type AuditOperation,
  type BackupResult,
  type CreateReplayEventPayload,
  type EdgeClient,
  type HealthLive,
  type HealthReady,
  type HistoryOverview,
  type HistoryPage,
  type HistoryPlot,
  type HistoryRecord,
  type HistorySeries,
  type HistoryStatus,
  type Machine,
  type MaintainResult,
  type MonitoringState,
  type ReplayEvent,
  type ReplayEventsPage,
  type ReviseReplayEventPayload,
  type SensorBinding,
  type SensorSummary,
  type SliceResult,
  type VibrationEvaluation,
  type WorkKind,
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
  type IioOperationRequest,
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

export class HttpError extends Error {
  constructor(
    message: string,
    public readonly status: number,
    public readonly code?: string,
  ) {
    super(message);
    this.name = "HttpError";
  }
}

let operatorToken = "";

export function setOperatorToken(token: string) {
  operatorToken = token.trim();
}

export function getOperatorToken(): string {
  return operatorToken;
}

export function hasOperatorToken(): boolean {
  return operatorToken.length > 0;
}

export function canSubmitCredentialsOnOrigin(
  loc: Pick<Location, "protocol" | "hostname"> | undefined = typeof window !== "undefined"
    ? window.location
    : undefined,
): boolean {
  if (!loc) return true;
  if (loc.protocol === "https:") return true;
  return (
    loc.hostname === "localhost" ||
    loc.hostname === "127.0.0.1" ||
    loc.hostname === "::1" ||
    loc.hostname === "[::1]"
  );
}

const isRecord = (v: unknown): v is Record<string, unknown> =>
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

export function adaptRawBatch(raw: unknown): RawBatch | null {
  if (!isRecord(raw)) return null;
  const expectedSamples = asNumber(raw.expectedSamples, 0);
  const sampleRate = asNumber(raw.sampleRate, 0);
  const scales = isRecord(raw.scales) ? raw.scales : null;
  const sx = scales ? asNullableNumber(scales.x) : null;
  const sy = scales ? asNullableNumber(scales.y) : null;
  const sz = scales ? asNullableNumber(scales.z) : null;
  const samples = Array.isArray(raw.samples) ? raw.samples : null;
  const q = isRecord(raw.quality) ? raw.quality : {};

  if (!samples || !expectedSamples || sx === null || sy === null || sz === null) return null;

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

  const publishedSamples = asNumber(q.publishedSamples, samples.length);
  const sequenceGaps = asNumber(q.sequenceGaps, 0);
  const crcErrors = asNumber(q.crcErrors, 0);
  const ignoredBytes = asNumber(q.ignoredBytes, 0);
  const frameErrors = asNumber(q.frameErrors, 0);
  const driverError = asNumber(q.error, 0);

  const batch: RawBatch = {
    id: asString(raw.id),
    source: raw.source === "manual" ? "manual" : "automatic",
    operationId: asString(raw.operationId),
    at: asString(raw.at),
    sampleRate,
    expectedSamples,
    complete:
      samples.length === expectedSamples &&
      publishedSamples === expectedSamples &&
      driverError === 0 &&
      sequenceGaps === 0 &&
      crcErrors === 0 &&
      ignoredBytes === 0 &&
      frameErrors === 0,
    unit: "m/s²",
    sourceClock: asString(raw.sourceClock),
    axes: { x, y, z },
    quality: {
      packets: asNumber(q.packets, 0),
      elapsedMs: asNumber(q.elapsedMs, 0),
      sequenceGaps,
      crcErrors,
      frameErrors,
      bufferDrops: 0,
      ignoredBytes,
      drainSequenceGaps: 0,
      drainCrcErrors: 0,
    },
  };
  return validRawBatch(batch) ? batch : null;
}

export function adaptSoundBatch(raw: unknown): SoundBatch | null {
  if (!isRecord(raw) || !Array.isArray(raw.samples)) return null;
  const q = isRecord(raw.quality) ? raw.quality : {};
  const expectedSamples = asNumber(raw.expectedSamples, 0);
  const publishedSamples = asNumber(q.publishedSamples, raw.samples.length);
  const sequenceGaps = asNumber(q.sequenceGaps, 0);
  const crcErrors = asNumber(q.crcErrors, 0);
  const ignoredBytes = asNumber(q.ignoredBytes, 0);
  const driverError = asNumber(q.error, 0);
  const complete =
    raw.samples.length === expectedSamples &&
    publishedSamples === expectedSamples &&
    driverError === 0 &&
    sequenceGaps === 0 &&
    crcErrors === 0 &&
    ignoredBytes === 0;

  const candidate: SoundBatch = {
    id: asString(raw.id),
    source: raw.source === "manual" ? "manual" : "automatic",
    operationId: asString(raw.operationId),
    revision: asString(raw.revision),
    deviceGeneration: asString(raw.deviceGeneration),
    at: asString(raw.at),
    timeBasis: "host_completed",
    sampleRate: asNumber(raw.sampleRate, 16000),
    expectedSamples,
    unit: "count",
    complete,
    samples: raw.samples as number[],
    sourceClock: asString(raw.sourceClock),
    firstIioTimestampNs: asString(raw.firstIioTimestampNs),
    lastIioTimestampNs: asString(raw.lastIioTimestampNs),
    quality: {
      packets: asNumber(q.packets, 0),
      sequenceGaps,
      crcErrors,
      ignoredBytes,
      bufferDrops: 0,
      driverError,
      receivedSamples: publishedSamples,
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

function adaptSensorSummary(raw: unknown): SensorSummary {
  if (!isRecord(raw) || typeof raw.id !== "string") {
    throw new Error("服务端返回的传感器摘要格式无效。");
  }
  const model: SensorModel = raw.model === "xyz" ? "xyz" : "xyzs";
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
    name: asString(raw.name, raw.id),
    port: asString(raw.port, "—"),
    model,
    revision: asString(raw.revision, "1"),
    deviceGeneration: asString(raw.deviceGeneration),
    receivedAt: asString(raw.receivedAt, new Date().toISOString()),
    validForMs: asNumber(raw.validForMs, 15000),
    online: asBool(raw.online),
    machineId: asString(raw.machineId),
    point: asString(raw.point),
    baudRate: asNullableNumber(raw.baudRate),
    sampleRate: asNullableNumber(raw.sampleRate),
    error: adaptError(raw.error),
    acquisition: adaptAcquisition(raw.acquisition),
    configurationBusy: asBool(raw.configurationBusy),
    deviceCapabilities: adaptDeviceCapabilities(raw.deviceCapabilities),
    temperatureC: val("temp"),
    accelRmsMax: maxNumeric([val("accel_x_rms"), val("accel_y_rms"), val("accel_z_rms")]),
    velocityRmsMax: maxNumeric([val("velocity_x_rms"), val("velocity_y_rms"), val("velocity_z_rms")]),
    soundRmsDb: model === "xyzs" ? val("count0_sound_rms_db") : null,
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
  const model: SensorModel = raw.model === "xyz" ? "xyz" : "xyzs";
  const mappingRaw = isRecord(raw.mapping) ? raw.mapping : null;
  const featureRaw = isRecord(raw.feature) ? raw.feature : {};
  const featureValuesRaw = isRecord(featureRaw.values) ? featureRaw.values : {};

  const latestValues: Record<string, LatestValue> = {};
  for (const [key, item] of Object.entries(featureValuesRaw)) {
    if (!isRecord(item)) continue;
    latestValues[key] = {
      raw: asNullableNumber(item.raw),
      scale: asNullableNumber(item.scale),
      offset: asNullableNumber(item.offset),
      iioValue: asNullableNumber(item.iioValue),
      iioUnit: typeof item.iioUnit === "string" ? item.iioUnit : null,
      value: asNullableNumber(item.value),
      unit: typeof item.unit === "string" ? item.unit : null,
      at: asString(item.at),
      ...(adaptError(item.error) ? { error: adaptError(item.error)! } : {}),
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
    name: asString(raw.name, raw.id),
    port: asString(raw.port, "—"),
    source: "device",
    model,
    online: asBool(raw.online),
    revision: asString(raw.revision, "1"),
    receivedAt: asString(raw.receivedAt, new Date().toISOString()),
    validForMs: asNumber(raw.validForMs, 15000),
    deviceGeneration: asString(raw.deviceGeneration),
    baudRate: asNullableNumber(raw.baudRate),
    sampleRate: asNullableNumber(raw.sampleRate),
    error: adaptError(raw.error),
    controlAttributeError: adaptError(raw.controlAttributeError),
    configurationBusy: asBool(raw.configurationBusy),
    acquisition: adaptAcquisition(raw.acquisition),
    featureMeta: {
      at: asString(featureRaw.at),
      sampleAgeMs: asNullableNumber(featureRaw.sampleAgeMs),
      fresh: asBool(featureRaw.fresh),
      busy: asBool(featureRaw.busy),
    },
    mapping: {
      parent: mappingRaw && typeof mappingRaw.parent === "string" ? mappingRaw.parent : null,
      featureDevice:
        mappingRaw && typeof mappingRaw.featureDevice === "string"
          ? mappingRaw.featureDevice
          : null,
      rawDevice:
        mappingRaw && typeof mappingRaw.rawDevice === "string" ? mappingRaw.rawDevice : null,
      soundDevice:
        mappingRaw && typeof mappingRaw.soundDevice === "string" ? mappingRaw.soundDevice : null,
      featureName: model === "xyzs" ? "ssf_mems_xyzs" : "ssf_mems_xyz",
      rawName: model === "xyzs" ? "ssf_mems_xyzs_raw" : "ssf_mems_xyz_raw",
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
    deviceCapabilities: adaptDeviceCapabilities(raw.deviceCapabilities),
  };

  return validateTelemetry(telemetry);
}

function adaptOperation(raw: unknown): DeviceOperation {
  if (!isRecord(raw) || typeof raw.id !== "string") {
    throw new Error("设备操作响应格式无效。");
  }
  const op = raw as unknown as DeviceOperation;
  return raw.result
    ? { ...op, result: adaptTelemetry(raw.result) }
    : op;
}

export function buildIioOperationBody(payload: IioOperationRequest): Record<string, unknown> {
  if ("settings" in payload) {
    // Backend strictly enforces exactly 4 keys for composite settings operations.
    return {
      settings: payload.settings,
      expectedRevision: payload.expectedRevision,
      expectedDeviceGeneration: payload.expectedDeviceGeneration,
      clientRequestId: payload.clientRequestId,
    };
  }
  // Backend strictly enforces exactly 5 keys for single attribute / capture operations.
  return {
    key: payload.key,
    value: payload.value,
    expectedRevision: payload.expectedRevision,
    expectedDeviceGeneration: payload.expectedDeviceGeneration,
    clientRequestId: payload.clientRequestId,
  };
}

function apiBase(): string {
  const configured = (import.meta.env.VITE_API_BASE_URL || "").replace(/\/$/, "");
  return `${configured}/api/v1`;
}

async function httpRequest<T>(
  path: string,
  options: {
    method?: "GET" | "POST";
    body?: unknown;
    signal?: AbortSignal;
    acceptStatuses?: number[];
    timeoutMs?: number;
  } = {},
): Promise<{ status: number; data: T }> {
  const { method = "GET", body, signal, acceptStatuses = [], timeoutMs = 12_000 } = options;
  const controller = new AbortController();
  const onAbort = () => controller.abort(signal?.reason);
  if (signal?.aborted) onAbort();
  else signal?.addEventListener("abort", onAbort, { once: true });
  const timer = setTimeout(
    () => controller.abort(new DOMException("请求超时", "TimeoutError")),
    timeoutMs,
  );

  try {
    const headers: Record<string, string> = {};
    if (body !== undefined) {
      headers["Content-Type"] = "application/json";
    }
    if (method === "POST" && operatorToken) {
      headers.Authorization = `Bearer ${operatorToken}`;
    }

    const response = await fetch(apiBase() + path, {
      method,
      credentials: "same-origin",
      headers,
      body: body === undefined ? undefined : JSON.stringify(body),
      signal: controller.signal,
    });

    const accepted = response.ok || acceptStatuses.includes(response.status);
    const payload = await response.json().catch(() => {
      if (!accepted) {
        throw new HttpError(`服务返回 ${response.status}`, response.status);
      }
      throw new Error("服务返回了无法解析的 JSON 数据。");
    });

    if (!accepted) {
      const msg = isRecord(payload) && typeof payload.message === "string"
        ? payload.message
        : `服务返回 ${response.status}`;
      const code = isRecord(payload) && typeof payload.code === "string"
        ? payload.code
        : undefined;
      throw new HttpError(msg, response.status, code);
    }

    return { status: response.status, data: payload as T };
  } catch (error) {
    if (
      controller.signal.reason &&
      typeof controller.signal.reason === "object" &&
      "name" in controller.signal.reason &&
      (controller.signal.reason as { name?: string }).name === "TimeoutError"
    ) {
      throw new DOMException(
        "请求超时。设备任务可能仍在后台执行，请刷新状态后确认结果。",
        "TimeoutError",
      );
    }
    throw error;
  } finally {
    clearTimeout(timer);
    signal?.removeEventListener("abort", onAbort);
  }
}

export const httpClient: EdgeClient = {
  isMock: false,

  async snapshot(signal) {
    const { data } = await httpRequest<unknown>("/snapshot", { signal });
    return adaptSnapshot(data);
  },

  async telemetry(sensorId, signal) {
    const { data } = await httpRequest<unknown>(
      `/sensors/${encodeURIComponent(sensorId)}/telemetry`,
      { signal },
    );
    return adaptTelemetry(data);
  },

  async submitIioOperation(sensorId, payload, signal) {
    const { data } = await httpRequest<unknown>(
      `/sensors/${encodeURIComponent(sensorId)}/iio/operations`,
      {
        method: "POST",
        body: buildIioOperationBody(payload),
        signal,
        timeoutMs: 15_000,
      },
    );
    return adaptOperation(data);
  },

  async getIioOperation(sensorId, operationId, signal) {
    const { data } = await httpRequest<unknown>(
      `/sensors/${encodeURIComponent(sensorId)}/iio/operations/${encodeURIComponent(operationId)}`,
      { signal },
    );
    return adaptOperation(data);
  },

  async healthLive(signal) {
    const { data } = await httpRequest<HealthLive>("/health/live", { signal });
    return data;
  },

  async healthReady(signal) {
    const { status, data } = await httpRequest<Omit<HealthReady, "httpStatus">>(
      "/health/ready",
      { signal, acceptStatuses: [503] },
    );
    return { ...data, httpStatus: status };
  },

  async monitoringState(signal) {
    const { data } = await httpRequest<MonitoringState>("/monitoring", { signal });
    return data;
  },

  async saveMachine(machine) {
    const { data } = await httpRequest<unknown>("/machines", {
      method: "POST",
      body: machine,
    });
    return adaptSnapshot(data);
  },

  async saveBinding(binding: SensorBinding) {
    const { data } = await httpRequest<unknown>("/monitoring/bindings", {
      method: "POST",
      body: binding,
    });
    return adaptSnapshot(data);
  },

  async recordWork(work: {
    machineId: string;
    kind: WorkKind;
    rpm?: number;
    loadPercent?: number;
    note?: string;
  }) {
    const { data } = await httpRequest<unknown>("/monitoring/work", {
      method: "POST",
      body: work,
    });
    return adaptSnapshot(data);
  },

  async acknowledgeAlarm(alarmId, note) {
    const { data } = await httpRequest<unknown>(
      `/alarms/${encodeURIComponent(alarmId)}/acknowledge`,
      { method: "POST", body: { note } },
    );
    return adaptSnapshot(data);
  },

  async historyStatus(signal) {
    const { data } = await httpRequest<HistoryStatus>("/history/status", { signal });
    return data;
  },

  async historySeries(sensorId, signal) {
    const items: HistorySeries[] = [];
    let cursor: string | null = null;
    for (let pageIndex = 0; pageIndex < 20; pageIndex += 1) {
      const params = new URLSearchParams({ limit: "500" });
      if (cursor) params.set("cursor", cursor);
      const { data } = await httpRequest<HistoryPage<HistorySeries>>(
        `/history/series?${params.toString()}`,
        { signal },
      );
      items.push(...(data.items || []));
      if (!data.hasMore || !data.nextCursor) break;
      cursor = data.nextCursor;
    }
    return sensorId ? items.filter((item) => item.sensorId === sensorId) : items;
  },

  async historyPlot(query, expectedIntervalUs, buckets = 400, signal) {
    const params = new URLSearchParams({
      sensorId: query.sensorId,
      dataType: query.dataType,
      unit: query.unit,
      startUs: String(Math.floor(query.startUs)),
      endUs: String(Math.floor(query.endUs)),
      buckets: String(buckets),
    });
    if (expectedIntervalUs > 0) {
      params.set("expectedIntervalUs", String(Math.floor(expectedIntervalUs)));
    }
    const { data } = await httpRequest<HistoryPlot>(
      `/history/plot?${params.toString()}`,
      { signal, timeoutMs: 20_000 },
    );
    return data;
  },

  async historyRecords(query, signal) {
    const params = new URLSearchParams({
      startUs: String(Math.floor(query.startUs)),
      endUs: String(Math.floor(query.endUs)),
      order: query.order || "desc",
      includePayload: query.includePayload === false ? "false" : "true",
      limit: String(query.limit ?? 100),
    });
    if (query.sensorId) params.set("sensorId", query.sensorId);
    if (query.dataType) params.set("dataType", query.dataType);
    if (query.unit) params.set("unit", query.unit);
    if (query.batchId) params.set("batchId", query.batchId);
    if (query.cursor) params.set("cursor", query.cursor);
    const { data } = await httpRequest<HistoryPage<HistoryRecord>>(
      `/history/records?${params.toString()}`,
      { signal, timeoutMs: 20_000 },
    );
    return data;
  },

  async historyBatch(row, signal) {
    const params = new URLSearchParams({
      sensorId: row.sensorId,
      dataType: row.dataType,
      unit: row.unit,
      startUs: String(row.timestampUs),
      endUs: String(Math.max(row.timestampUs + 1, row.timestampUs + row.durationUs + 1)),
      includePayload: "true",
      limit: "10",
    });
    if (row.batchId) params.set("batchId", row.batchId);
    const { data } = await httpRequest<HistoryPage<HistoryRecord>>(
      `/history/records?${params.toString()}`,
      { signal, timeoutMs: 20_000 },
    );
    const matched =
      data.items.find((item) => item.id === row.id) ?? data.items[0];
    if (!matched) {
      throw new Error("未在历史库中找到对应波形批次。");
    }
    if (extractWaveformChannels(matched).length === 0 && matched.samplesOmitted) {
      throw new Error("该批次点数过大，服务端已省略展开。");
    }
    return matched;
  },

  async historyOverview(query, signal) {
    const params = new URLSearchParams({
      startUs: String(Math.floor(query.startUs)),
      endUs: String(Math.floor(query.endUs)),
    });
    if (query.sensorId) params.set("sensorId", query.sensorId);
    const { data } = await httpRequest<HistoryOverview>(
      `/history/overview?${params.toString()}`,
      { signal, timeoutMs: 20_000 },
    );
    return data;
  },

  async historyEvents(query, signal) {
    const params = new URLSearchParams({
      startUs: String(Math.floor(query.startUs)),
      endUs: String(Math.floor(query.endUs)),
      lifecycle: query.lifecycle || "active",
      order: "desc",
      limit: String(query.limit ?? 100),
    });
    if (query.sensorId) params.set("sensorId", query.sensorId);
    if (query.cursor) params.set("cursor", query.cursor);
    const { data } = await httpRequest<ReplayEventsPage>(
      `/history/events?${params.toString()}`,
      { signal },
    );
    return data;
  },

  async createHistoryEvent(payload: CreateReplayEventPayload) {
    const { data } = await httpRequest<{ duplicate: boolean; event: ReplayEvent }>(
      "/history/events",
      { method: "POST", body: payload },
    );
    return data;
  },

  async reviseHistoryEvent(eventId: string, payload: ReviseReplayEventPayload) {
    const { data } = await httpRequest<{ duplicate: boolean; event: ReplayEvent }>(
      `/history/events/${encodeURIComponent(eventId)}/revise`,
      { method: "POST", body: payload },
    );
    return data;
  },

  async confirmHistoryEvent(eventId, payload) {
    const { data } = await httpRequest<{ duplicate: boolean; event: ReplayEvent }>(
      `/history/events/${encodeURIComponent(eventId)}/confirm`,
      { method: "POST", body: payload },
    );
    return data;
  },

  async noteHistoryEvent(eventId, payload) {
    const { data } = await httpRequest<{ duplicate: boolean; event: ReplayEvent }>(
      `/history/events/${encodeURIComponent(eventId)}/note`,
      { method: "POST", body: payload },
    );
    return data;
  },

  async revokeHistoryEvent(eventId, payload) {
    const { data } = await httpRequest<{ duplicate: boolean; event: ReplayEvent }>(
      `/history/events/${encodeURIComponent(eventId)}/revoke`,
      { method: "POST", body: payload },
    );
    return data;
  },

  async historyEventEvidence(eventId, limit = 100, signal) {
    const params = new URLSearchParams({ limit: String(limit) });
    const { data } = await httpRequest<HistoryPage<HistoryRecord>>(
      `/history/events/${encodeURIComponent(eventId)}/evidence?${params.toString()}`,
      { signal },
    );
    return data;
  },

  async maintainHistory() {
    const { data } = await httpRequest<MaintainResult>("/history/maintain", {
      method: "POST",
      body: {},
      timeoutMs: 30_000,
    });
    return data;
  },

  async exportHistorySlice(payload) {
    const { data } = await httpRequest<SliceResult>("/history/slices", {
      method: "POST",
      body: payload,
      timeoutMs: 30_000,
    });
    return data;
  },

  async createHistoryBackup(name) {
    const { data } = await httpRequest<BackupResult>("/history/backups", {
      method: "POST",
      body: { name },
      timeoutMs: 60_000,
    });
    return data;
  },
};
