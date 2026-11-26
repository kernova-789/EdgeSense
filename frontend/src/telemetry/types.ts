import type { SensorModel } from "./iio";
import type { DeviceCapabilities, ServiceCapabilities } from "../capabilities";

export interface AttributeCapability {
  supported: boolean;
  present: boolean | null;
  access: "read" | "readwrite" | "write";
  readPolicy: "periodic" | "session" | "slow" | "never";
  required: boolean;
  reason: string;
}

export interface SoundStatus {
  active: boolean;
  packets: number;
  sequenceGaps: number;
  crcErrors: number;
  ignoredBytes: number;
  bufferDrops: number;
  captures: number;
  error: number;
}

/** A validated single sound capture. Counts have no acoustic calibration. */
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

export interface LatestValue {
  raw: number | null;
  scale: number | null;
  offset: number | null;
  iioValue: number | null;
  iioUnit: string | null;
  value: number | null;
  unit: string | null;
  at: string;
  error?: { code: string; message: string; errno: number };
}

export interface IioValue {
  value: string | null;
  at: string;
  error?: string;
}

/** Values are physical units, not the IIO binary/raw integer encoding. */
export interface FeatureSample {
  at: string;
  values: Record<string, number | null>;
}

export interface RawBatch {
  id: string;
  at: string;
  sampleRate: number;
  expectedSamples: number;
  complete: boolean;
  unit: "m/s²";
  axes: Record<"x" | "y" | "z", number[]>;
  quality: {
    sequenceGaps: number;
    crcErrors: number;
    bufferDrops: number;
    ignoredBytes: number;
    drainSequenceGaps: number;
    drainCrcErrors: number;
  };
}

export interface SensorTelemetry {
  sensorId: string;
  source: "mock" | "device";
  model: SensorModel;
  revision: string;
  receivedAt: string;
  deviceGeneration?: string;
  mapping: {
    featureDevice: string | null;
    rawDevice: string | null;
    featureName: string;
    rawName: string;
    soundDevice?: string | null;
    soundName?: string | null;
  };
  /** Exact keys: feature/sensor_baudrate, raw/buffer/enable, etc. */
  attributes: Record<string, IioValue>;
  features: FeatureSample[];
  rawBatch: RawBatch | null;
  serviceCapabilities?: ServiceCapabilities;
  deviceCapabilities?: DeviceCapabilities;
  attributeCapabilities?: Record<string, AttributeCapability>;
  soundStatus?: SoundStatus | null;
  soundBatch?: SoundBatch | null;
  soundCaptureWaitingCleanup?: boolean;
  latestValues?: Record<string, LatestValue>;
}

export interface IioWriteRequest {
  key: string;
  value: string;
  expectedRevision: string;
  clientRequestId?: string;
  expectedDeviceGeneration?: string;
}

export interface IioOperation {
  id: string;
  sensorId: string;
  key: string;
  value: string;
  state: "queued" | "running" | "succeeded" | "failed";
  message: string;
  submittedAt: string;
  clientRequestId?: string;
  finishedAt?: string;
  error?: string;
  result?: SensorTelemetry;
}

export function validSoundBatch(batch: unknown): batch is SoundBatch {
  if (!batch || typeof batch !== "object" || Array.isArray(batch)) return false;
  const value = batch as Record<string, unknown>;
  const positiveTimestamp = (timestamp: unknown): timestamp is string =>
    typeof timestamp === "string" && /^[1-9][0-9]{0,18}$/.test(timestamp) &&
    BigInt(timestamp) <= 9223372036854775807n;
  if (!["id", "revision", "deviceGeneration", "sourceClock"].every(key =>
    typeof value[key] === "string" && value[key].length > 0 && value[key].length <= 256) ||
    typeof value.operationId !== "string" || value.operationId.length > 256 ||
    (value.operationId.length === 0 && value.source !== "automatic") ||
    typeof value.at !== "string" || !Number.isFinite(Date.parse(value.at)) ||
    value.timeBasis !== "host_completed" || value.sampleRate !== 16000 || value.expectedSamples !== 4096 ||
    value.unit !== "count" || value.complete !== true || !Array.isArray(value.samples) ||
    value.samples.length !== 4096 || !value.samples.every(sample => Number.isInteger(sample) &&
      sample >= -2147483648 && sample <= 2147483647) ||
    !positiveTimestamp(value.firstIioTimestampNs) || !positiveTimestamp(value.lastIioTimestampNs) ||
    BigInt(value.lastIioTimestampNs) < BigInt(value.firstIioTimestampNs)) return false;
  const quality = value.quality;
  return !!quality && typeof quality === "object" && !Array.isArray(quality) &&
    (quality as SoundBatch["quality"]).packets === 64 &&
    (quality as SoundBatch["quality"]).receivedSamples === 4096 &&
    ["sequenceGaps", "crcErrors", "ignoredBytes", "bufferDrops", "driverError"].every(key =>
      (quality as Record<string, unknown>)[key] === 0);
}

export function validRawBatch(batch: RawBatch | null): batch is RawBatch {
  if (
    !batch ||
    !batch.complete ||
    ![1024, 2048, 4096, 8192, 16384, 32768].includes(batch.expectedSamples) ||
    batch.unit !== "m/s²" ||
    !Number.isFinite(batch.sampleRate) ||
    batch.sampleRate <= 0
  )
    return false;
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
    ["x", "y", "z"].every((key) => {
      const values = batch.axes?.[key as "x" | "y" | "z"];
      return (
        Array.isArray(values) &&
        values.length === batch.expectedSamples &&
        values.every(Number.isFinite)
      );
    })
  );
}
