import type { SensorModel } from "./iio";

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
  mapping: {
    featureDevice: string | null;
    rawDevice: string | null;
    featureName: string;
    rawName: string;
  };
  /** Exact keys: feature/sensor_baudrate, raw/buffer/enable, etc. */
  attributes: Record<string, IioValue>;
  features: FeatureSample[];
  rawBatch: RawBatch | null;
}

export interface IioWriteRequest {
  key: string;
  value: string;
  expectedRevision: string;
}

export interface IioOperation {
  id: string;
  sensorId: string;
  key: string;
  value: string;
  state: "queued" | "running" | "succeeded" | "failed";
  message: string;
  submittedAt: string;
  finishedAt?: string;
  error?: string;
  result?: SensorTelemetry;
}

export function validRawBatch(batch: RawBatch | null): batch is RawBatch {
  if (
    !batch ||
    !batch.complete ||
    batch.expectedSamples !== 1024 ||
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
