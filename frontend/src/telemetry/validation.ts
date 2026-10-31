import { validSoundBatch, type SensorTelemetry } from "./types";
import { validDeviceCapabilities, validServiceCapabilities } from "../capabilities";
const object = (v: unknown): v is Record<string, unknown> =>
  !!v && typeof v === "object" && !Array.isArray(v);
/** Reject damaged container shapes before reactive rendering; partial values remain null. */
export function validateTelemetry(value: unknown): SensorTelemetry {
  const bad = (): never => {
    throw new Error("传感器数据格式不完整，请检查服务端接口。");
  };
  if (
    !object(value) ||
    typeof value.sensorId !== "string" ||
    !value.sensorId ||
    typeof value.model !== "string" ||
    !["xyzs", "xyz"].includes(value.model) ||
    typeof value.source !== "string" ||
    !["mock", "device"].includes(value.source) ||
    typeof value.revision !== "string" ||
    typeof value.receivedAt !== "string" ||
    !Number.isFinite(Date.parse(value.receivedAt))
  )
    return bad();
  const mapping = value.mapping;
  if (
    !object(mapping) ||
    !["featureName", "rawName"].every((k) => typeof mapping[k] === "string")
  )
    return bad();
  for (const k of ["featureDevice", "rawDevice"])
    if (mapping[k] !== null && typeof mapping[k] !== "string") return bad();
  for (const k of ["soundDevice", "soundName"])
    if (mapping[k] !== undefined && mapping[k] !== null && typeof mapping[k] !== "string") return bad();
  if (value.serviceCapabilities !== undefined && !validServiceCapabilities(value.serviceCapabilities)) return bad();
  if (value.deviceGeneration !== undefined && (typeof value.deviceGeneration !== "string" || value.deviceGeneration.length > 256)) return bad();
  if (value.soundCaptureWaitingCleanup !== undefined && typeof value.soundCaptureWaitingCleanup !== "boolean") return bad();
  if (value.soundBatch !== undefined && value.soundBatch !== null &&
    (!validSoundBatch(value.soundBatch) || value.soundBatch.revision !== value.revision ||
      !value.deviceGeneration || value.soundBatch.deviceGeneration !== value.deviceGeneration || value.model !== "xyzs")) return bad();
  if (value.deviceCapabilities !== undefined && !validDeviceCapabilities(value.deviceCapabilities)) return bad();
  if (value.attributeCapabilities !== undefined && (!object(value.attributeCapabilities) ||
    !Object.values(value.attributeCapabilities).every(a => object(a) && typeof a.supported === "boolean" &&
      (a.present === null || typeof a.present === "boolean") && typeof a.required === "boolean" && typeof a.reason === "string" &&
      ["read", "readwrite", "write"].includes(String(a.access)) && ["periodic", "session", "slow", "never"].includes(String(a.readPolicy))))) return bad();
  if (value.soundStatus !== undefined && value.soundStatus !== null) {
    const status = value.soundStatus;
    if (!object(status) || typeof status.active !== "boolean" ||
      !["packets", "sequenceGaps", "crcErrors", "ignoredBytes", "bufferDrops", "captures"].every(key =>
        typeof status[key] === "number" && Number.isInteger(status[key]) && status[key] >= 0 && status[key] <= 4294967295) ||
      typeof status.error !== "number" || !Number.isInteger(status.error) || status.error > 0 || status.error < -2147483648)
      return bad();
  }
  if (value.latestValues !== undefined && (!object(value.latestValues) ||
    !Object.values(value.latestValues).every(item => object(item) && typeof item.at === "string" &&
      ["raw", "scale", "offset", "iioValue", "value"].every(key => item[key] === null || (typeof item[key] === "number" && Number.isFinite(item[key]))) &&
      ["iioUnit", "unit"].every(key => item[key] === null || typeof item[key] === "string") &&
      (item.error === undefined || (object(item.error) && typeof item.error.code === "string" && typeof item.error.message === "string" && Number.isInteger(item.error.errno)))))) return bad();
  if (
    !object(value.attributes) ||
    !Object.values(value.attributes).every(
      (a) =>
        object(a) &&
        (a.value === null || typeof a.value === "string") &&
        typeof a.at === "string" &&
        (a.error === undefined || typeof a.error === "string"),
    )
  )
    return bad();
  if (
    !Array.isArray(value.features) ||
    value.features.length > 1000 ||
    !value.features.every(
      (f) =>
        object(f) &&
        typeof f.at === "string" &&
        Number.isFinite(Date.parse(f.at)) &&
        object(f.values) &&
        Object.values(f.values).every(
          (v) => v === null || (typeof v === "number" && Number.isFinite(v)),
        ),
    )
  )
    return bad();
  if (value.rawBatch !== null && !object(value.rawBatch)) return bad();
  const telemetry = value as unknown as SensorTelemetry;
  return telemetry.features.length > 120
    ? { ...telemetry, features: telemetry.features.slice(-120) }
    : telemetry;
}
