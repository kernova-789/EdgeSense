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
  return sameRecord(leftMetadata, rightMetadata) && sameRecord(leftQuality, rightQuality) &&
    leftSamples.length === rightSamples.length && leftSamples.every((sample, index) => sample === rightSamples[index]);
}

/** Polls contain new JSON objects even when no measurement has arrived.
 * Reuse only identical immutable signals; status, errors, timestamps and
 * revisions always come from the new response. Compare values as well as IDs
 * so corrected history and quality failures cannot be hidden by the cache.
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
  )
    return incoming;
  return {
    ...incoming,
    features: sameHistory(previous.features, incoming.features)
      ? previous.features
      : incoming.features,
    rawBatch: sameBatch(previous.rawBatch, incoming.rawBatch)
      ? previous.rawBatch
      : incoming.rawBatch,
    soundBatch: sameSoundBatch(previous.soundBatch, incoming.soundBatch)
      ? previous.soundBatch
      : incoming.soundBatch,
  };
}
