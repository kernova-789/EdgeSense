import type { SensorTelemetry } from "./types";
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
