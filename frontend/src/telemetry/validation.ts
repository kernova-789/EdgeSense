import { validSoundBatch, type SensorTelemetry } from "./types";

const isRecord = (v: unknown): v is Record<string, unknown> =>
  !!v && typeof v === "object" && !Array.isArray(v);

/** Reject malformed telemetry containers before rendering. */
export function validateTelemetry(value: unknown): SensorTelemetry {
  const bad = (): never => {
    throw new Error("传感器数据格式不完整，请检查服务端接口。");
  };
  if (
    !isRecord(value) ||
    typeof value.sensorId !== "string" ||
    !value.sensorId ||
    typeof value.model !== "string" ||
    !["xyzs", "xyz"].includes(value.model) ||
    typeof value.source !== "string" ||
    !["mock", "device"].includes(value.source) ||
    typeof value.revision !== "string" ||
    typeof value.receivedAt !== "string" ||
    !Number.isFinite(Date.parse(value.receivedAt))
  ) {
    return bad();
  }
  const mapping = value.mapping;
  if (
    !isRecord(mapping) ||
    !["featureName", "rawName"].every((k) => typeof mapping[k] === "string")
  ) {
    return bad();
  }
  for (const k of ["featureDevice", "rawDevice", "soundDevice"]) {
    if (mapping[k] !== undefined && mapping[k] !== null && typeof mapping[k] !== "string") {
      return bad();
    }
  }
  if (
    value.deviceGeneration !== undefined &&
    (typeof value.deviceGeneration !== "string" || value.deviceGeneration.length > 256)
  ) {
    return bad();
  }
  if (
    value.soundBatch !== undefined &&
    value.soundBatch !== null &&
    (!validSoundBatch(value.soundBatch) ||
      value.soundBatch.revision !== value.revision ||
      !value.deviceGeneration ||
      value.soundBatch.deviceGeneration !== value.deviceGeneration ||
      value.model !== "xyzs")
  ) {
    return bad();
  }
  if (
    !isRecord(value.attributes) ||
    !Object.values(value.attributes).every(
      (a) =>
        isRecord(a) &&
        (a.value === null || typeof a.value === "string") &&
        typeof a.at === "string" &&
        (a.error === undefined || typeof a.error === "string"),
    )
  ) {
    return bad();
  }
  if (
    !Array.isArray(value.features) ||
    value.features.length > 1000 ||
    !value.features.every(
      (f) =>
        isRecord(f) &&
        typeof f.at === "string" &&
        Number.isFinite(Date.parse(f.at)) &&
        isRecord(f.values) &&
        Object.values(f.values).every(
          (v) => v === null || (typeof v === "number" && Number.isFinite(v)),
        ),
    )
  ) {
    return bad();
  }
  if (value.rawBatch !== null && !isRecord(value.rawBatch)) return bad();
  const telemetry = value as unknown as SensorTelemetry;
  return telemetry.features.length > 120
    ? { ...telemetry, features: telemetry.features.slice(-120) }
    : telemetry;
}
