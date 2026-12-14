import type { FeatureSample, RawBatch, SensorTelemetry, SoundBatch } from "./types";

function sameRecord<T extends object>(left: T, right: T) {
  if (left === right) return true;
  if (!left || !right) return false;
  const keys = Object.keys(left) as Array<keyof T>;
  return (
    keys.length === Object.keys(right).length &&
    keys.every(
      (key) =>
        Object.prototype.hasOwnProperty.call(right, key) &&
        Object.is(left[key], right[key]),
    )
  );
}

function sameHistory(left: FeatureSample[], right: FeatureSample[]) {
  return (
    left === right ||
    (left.length === right.length &&
      left.every(
        (sample, index) =>
          sample.at === right[index]!.at &&
          sameRecord(sample.values, right[index]!.values),
      ))
  );
}

function sameBatch(left: RawBatch | null, right: RawBatch | null) {
  if (left === right) return true;
  if (!left || !right) return false;
  return (
    left.id === right.id &&
    left.at === right.at &&
    left.sampleRate === right.sampleRate &&
    left.expectedSamples === right.expectedSamples &&
    left.complete === right.complete &&
    left.unit === right.unit &&
    sameRecord(left.quality, right.quality) &&
    (["x", "y", "z"] as const).every((axis) => {
      const a = left.axes?.[axis];
      const b = right.axes?.[axis];
      return (
        a === b ||
        (Array.isArray(a) &&
          Array.isArray(b) &&
          a.length === b.length &&
          a.every((value, index) => Object.is(value, b[index])))
      );
    })
  );
}

function sameSoundBatch(left: SoundBatch | null | undefined, right: SoundBatch | null | undefined) {
  if (left === right) return true;
  if (!left || !right) return false;
  const { samples: leftSamples, quality: leftQuality, ...leftMetadata } = left;
  const { samples: rightSamples, quality: rightQuality, ...rightMetadata } = right;
  return (
    sameRecord(leftMetadata, rightMetadata) &&
    sameRecord(leftQuality, rightQuality) &&
    leftSamples.length === rightSamples.length &&
    leftSamples.every((sample, index) => sample === rightSamples[index])
  );
}

/**
 * Append a fresh feature snapshot from `incoming.latestValues` into the rolling
 * 120-sample feature trend buffer whenever `featureMeta.at` advances.
 * Keeps charts alive in real device mode where the backend only returns the latest sample.
 */
export function accumulateFeatureHistory(
  previous: FeatureSample[],
  incoming: SensorTelemetry,
  maxSamples = 120,
): FeatureSample[] {
  if (incoming.features.length > 0) {
    return incoming.features.length > maxSamples
      ? incoming.features.slice(-maxSamples)
      : incoming.features;
  }
  const at = incoming.featureMeta?.at;
  if (
    !incoming.online ||
    !incoming.featureMeta?.fresh ||
    !at ||
    !Number.isFinite(Date.parse(at)) ||
    !incoming.latestValues
  ) {
    return previous;
  }
  const values: Record<string, number | null> = {};
  let hasAny = false;
  for (const [key, item] of Object.entries(incoming.latestValues)) {
    if (typeof item.value === "number" && Number.isFinite(item.value)) {
      values[key] = item.value;
      hasAny = true;
    } else {
      values[key] = null;
    }
  }
  if (!hasAny) return previous;
  const last = previous.at(-1);
  if (last) {
    const lastMs = Date.parse(last.at);
    const nextMs = Date.parse(at);
    if (last.at === at && sameRecord(last.values, values)) return previous;
    if (nextMs <= lastMs) {
      if (sameRecord(last.values, values)) return previous;
      return [...previous.slice(0, -1), { at: last.at, values }];
    }
  }
  const next = [...previous, { at, values }];
  return next.length > maxSamples ? next.slice(-maxSamples) : next;
}

/**
 * Polls return fresh JSON objects even when waveforms haven't changed.
 * Reuse identical immutable arrays to prevent redundant Canvas / FFT recomputation,
 * while rolling forward real-time feature snapshots.
 */
export function reuseTelemetrySignals(
  previous: SensorTelemetry | null,
  incoming: SensorTelemetry,
): SensorTelemetry {
  if (
    !previous ||
    previous.sensorId !== incoming.sensorId ||
    previous.model !== incoming.model ||
    previous.source !== incoming.source ||
    previous.revision !== incoming.revision ||
    previous.deviceGeneration !== incoming.deviceGeneration
  ) {
    const accumulated = accumulateFeatureHistory([], incoming);
    return accumulated.length === 0 && incoming.features.length === 0
      ? incoming
      : {
          ...incoming,
          features: accumulated,
        };
  }
  const mergedFeatures = accumulateFeatureHistory(previous.features, incoming);
  return {
    ...incoming,
    features: sameHistory(previous.features, mergedFeatures)
      ? previous.features
      : mergedFeatures,
    rawBatch: sameBatch(previous.rawBatch, incoming.rawBatch)
      ? previous.rawBatch
      : incoming.rawBatch,
    soundBatch: sameSoundBatch(previous.soundBatch, incoming.soundBatch)
      ? previous.soundBatch
      : incoming.soundBatch,
  };
}
