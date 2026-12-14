import type { SensorModel } from "./iio";

export interface ApiErrorInfo {
  code: string;
  message: string;
  errno?: number;
}

export interface ServiceCapabilities {
  readOnly: boolean;
  featureObservation: boolean;
  featureCapture: boolean;
  rawCapture: boolean;
  soundCapture: boolean;
  configuration: boolean;
  historyStorage: boolean;
  firmwareUpdate: boolean;
  assetManagement?: boolean;
  alarmAcknowledgement?: boolean;
  aiTraining?: boolean;
}

export interface CapabilityState {
  supported: boolean;
  available: boolean;
  reason: string;
}

export interface DeviceCapabilities {
  featureObservation: CapabilityState;
  featureCapture: CapabilityState;
  rawCapture: CapabilityState;
  soundCapture: CapabilityState;
  configuration: CapabilityState;
  firmwareUpdate: CapabilityState;
}

export interface AttributeCapability {
  supported: boolean;
  present: boolean | null;
  access: "read" | "readwrite" | "write";
  readPolicy: "periodic" | "session" | "slow" | "never";
  required: boolean;
  reason: string;
}

export interface AcquisitionState {
  observedAt: string;
  connection: string;
  route: string;
  busy: boolean;
  manualActive: boolean;
  manualPending: boolean;
  idleReason: string;
  requestedMode: string;
  appliedMode: string;
  configVersion: number;
  appliedConfigVersion: number;
  configPending: boolean;
  featureValid: boolean;
}

export interface WaveformStatus {
  activeId?: string;
  id: string;
  source: number; // 1 = auto, 2 = manual
  expectedSamples: number;
  publishedSamples: number;
  samplingRateMillihz: number;
  packets: number;
  sequenceGaps: number;
  crcErrors: number;
  ignoredBytes: number;
  frameErrors: number;
  elapsedMs: number;
  error: number;
}

export interface WaveformHistoryEntry extends WaveformStatus {
  sequence: string;
}

export interface WaveformHistory {
  firstSequence: string;
  lastSequence: string;
  entries: WaveformHistoryEntry[];
}

export interface SoundBatch {
  id: string;
  source?: "manual" | "automatic";
  operationId: string;
  revision: string;
  deviceGeneration: string;
  at: string;
  timeBasis: "host_completed";
  sampleRate: number;
  expectedSamples: number;
  unit: "count";
  complete: boolean;
  samples: number[];
  sourceClock: string;
  firstIioTimestampNs: string;
  lastIioTimestampNs: string;
  quality: {
    packets: number;
    sequenceGaps: number;
    crcErrors: number;
    ignoredBytes: number;
    bufferDrops: number;
    driverError: number;
    receivedSamples: number;
  };
}

export interface RawBatch {
  id: string;
  source?: "manual" | "automatic";
  operationId?: string;
  at: string;
  sampleRate: number;
  expectedSamples: number;
  complete: boolean;
  unit: "m/s²";
  sourceClock?: string;
  axes: Record<"x" | "y" | "z", number[]>;
  quality: {
    packets?: number;
    elapsedMs?: number;
    sequenceGaps: number;
    crcErrors: number;
    frameErrors?: number;
    bufferDrops: number;
    ignoredBytes: number;
    drainSequenceGaps: number;
    drainCrcErrors: number;
  };
}

export interface LatestValue {
  raw: number | null;
  scale: number | null;
  offset: number | null;
  iioValue: number | null;
  iioUnit: string | null;
  value: number | null;
  unit: string | null;
  at: string;
  error?: ApiErrorInfo;
}

export interface IioValue {
  value: string | null;
  at: string;
  error?: string;
}

export interface FeatureSample {
  at: string;
  values: Record<string, number | null>;
}

export interface RouteScheduleConfig {
  supported: boolean;
  alternatingEnabled: boolean | null;
  durationMs: number | null;
}

export interface StructuredConfiguration {
  schedule: {
    mode: string | null;
    availableModes: string[];
    durationRangeMs: { min: number; max: number };
    routes: {
      feature: RouteScheduleConfig;
      raw: RouteScheduleConfig;
      sound: RouteScheduleConfig;
    };
    rawBatchSamples: number | null;
    availableRawBatchSamples: number[];
  };
  poll: {
    mode: string | null;
    availableModes: string[];
    effectiveIntervalMs: number | null;
    fixedIntervalMs: number | null;
    minIntervalMs: number | null;
    maxIntervalMs: number | null;
    intervalRangeMs: { min: number; max: number };
  };
  sensor: {
    baudrate: number | null;
    availableBaudrates: number[];
    samplingRateIndex: number | null;
    samplingFrequencyHz: number | null;
    availableSamplingRates: Array<{ index: number; frequencyHz: number }>;
    samplingLengthIndex: number | null;
    availableSamplingLengths: Array<{ index: number; samples: number }>;
    featureEnable: {
      supported: boolean;
      mask: number | null;
      range?: { min: number; max: number };
      flags: Record<string, boolean | null> | null;
    };
    parameterSwitch: string | null;
    firmwareVersion: number | null;
  };
  clocks: {
    availableClocks: string[];
    feature: string | null;
    raw: string | null;
    sound: string | null;
  };
}

export interface WaveformChannelInfo {
  supported: boolean;
  status: WaveformStatus | null;
  manualStatus: WaveformStatus | null;
  busy: boolean;
  streaming: boolean;
  streamError: ApiErrorInfo | null;
  waitingCleanup: boolean;
  cleanupRequired: boolean;
  history: WaveformHistory | null;
}

export interface SensorTelemetry {
  sensorId: string;
  name: string;
  port: string;
  source: "mock" | "device";
  model: SensorModel;
  online: boolean;
  revision: string;
  receivedAt: string;
  validForMs: number;
  deviceGeneration?: string;
  baudRate: number | null;
  sampleRate: number | null;
  error: ApiErrorInfo | null;
  controlAttributeError: ApiErrorInfo | null;
  configurationBusy: boolean;
  acquisition: AcquisitionState | null;
  featureMeta: {
    at: string;
    sampleAgeMs: number | null;
    fresh: boolean;
    busy: boolean;
  };
  mapping: {
    parent?: string | null;
    featureDevice: string | null;
    rawDevice: string | null;
    soundDevice: string | null;
    featureName: string;
    rawName: string;
    soundName: string;
  };
  attributes: Record<string, IioValue>;
  attributeCapabilities: Record<string, AttributeCapability>;
  configuration: StructuredConfiguration | null;
  latestValues: Record<string, LatestValue>;
  features: FeatureSample[];
  rawInfo: WaveformChannelInfo;
  soundInfo: WaveformChannelInfo;
  rawBatch: RawBatch | null;
  soundBatch: SoundBatch | null;
  serviceCapabilities: ServiceCapabilities;
  deviceCapabilities: DeviceCapabilities;
}

export interface SingleIioOperationRequest {
  key: string;
  value: string;
  expectedRevision: string;
  expectedDeviceGeneration: string;
  clientRequestId: string;
}

export interface CompositeIioOperationRequest {
  settings: Record<string, string>;
  expectedRevision: string;
  expectedDeviceGeneration: string;
  clientRequestId: string;
}

export type IioOperationRequest =
  | SingleIioOperationRequest
  | CompositeIioOperationRequest;

export interface OperationReadbackEntry {
  value: string;
  at: string;
}

export interface DeviceOperationReport {
  route: string;
  kind: string;
  phase: string;
  startedAt: string;
  finishedAt: string;
  cleanupRequired: boolean;
  error: ApiErrorInfo | null;
  cleanupErrors: ApiErrorInfo[];
  readback?: Record<string, OperationReadbackEntry>;
}

export interface DeviceOperation {
  id: string;
  sensorId: string;
  kind?: string;
  key: string;
  value: string;
  settings?: Record<string, string>;
  state: "queued" | "running" | "succeeded" | "failed";
  message: string;
  submittedAt: string;
  clientRequestId?: string;
  expectedRevision?: string;
  expectedDeviceGeneration?: string;
  batchId?: string;
  report?: DeviceOperationReport | null;
  result?: SensorTelemetry;
}

export function validSoundBatch(batch: unknown): batch is SoundBatch {
  if (!batch || typeof batch !== "object" || Array.isArray(batch)) return false;
  const value = batch as Record<string, unknown>;
  const positiveTimestamp = (timestamp: unknown): timestamp is string =>
    typeof timestamp === "string" &&
    /^[1-9][0-9]{0,18}$/.test(timestamp) &&
    BigInt(timestamp) <= 9223372036854775807n;
  if (
    !["id", "revision", "deviceGeneration", "sourceClock"].every(
      (key) =>
        typeof value[key] === "string" &&
        (value[key] as string).length > 0 &&
        (value[key] as string).length <= 256,
    ) ||
    typeof value.operationId !== "string" ||
    value.operationId.length > 256 ||
    (value.operationId.length === 0 && value.source !== "automatic") ||
    typeof value.at !== "string" ||
    !Number.isFinite(Date.parse(value.at)) ||
    value.timeBasis !== "host_completed" ||
    value.sampleRate !== 16000 ||
    value.expectedSamples !== 4096 ||
    value.unit !== "count" ||
    value.complete !== true ||
    !Array.isArray(value.samples) ||
    value.samples.length !== 4096 ||
    !value.samples.every(
      (sample) =>
        Number.isInteger(sample) && sample >= -2147483648 && sample <= 2147483647,
    ) ||
    !positiveTimestamp(value.firstIioTimestampNs) ||
    !positiveTimestamp(value.lastIioTimestampNs) ||
    BigInt(value.lastIioTimestampNs) < BigInt(value.firstIioTimestampNs)
  ) {
    return false;
  }
  const quality = value.quality;
  return (
    !!quality &&
    typeof quality === "object" &&
    !Array.isArray(quality) &&
    (quality as SoundBatch["quality"]).packets === 64 &&
    (quality as SoundBatch["quality"]).receivedSamples === 4096 &&
    ["sequenceGaps", "crcErrors", "ignoredBytes", "bufferDrops", "driverError"].every(
      (key) => (quality as Record<string, unknown>)[key] === 0,
    )
  );
}

export function validRawBatch(batch: RawBatch | null): batch is RawBatch {
  if (
    !batch ||
    !batch.complete ||
    ![1024, 2048, 4096, 8192, 16384, 32768].includes(batch.expectedSamples) ||
    batch.unit !== "m/s²" ||
    !Number.isFinite(batch.sampleRate) ||
    batch.sampleRate <= 0
  ) {
    return false;
  }
  const qualityKeys = [
    "sequenceGaps",
    "crcErrors",
    "bufferDrops",
    "ignoredBytes",
    "drainSequenceGaps",
    "drainCrcErrors",
  ] as const;
  return (
    qualityKeys.every((key) => batch.quality?.[key] === 0) &&
    (["x", "y", "z"] as const).every((key) => {
      const values = batch.axes?.[key];
      return (
        Array.isArray(values) &&
        values.length === batch.expectedSamples &&
        values.every(Number.isFinite)
      );
    })
  );
}
