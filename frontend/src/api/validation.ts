import type { Snapshot } from "../domain";
import { validDeviceCapabilities, validServiceCapabilities } from "../capabilities";
const object = (v: unknown): v is Record<string, any> =>
  !!v && typeof v === "object" && !Array.isArray(v);
const text = (v: unknown) => typeof v === "string";
const finite = (v: unknown) => typeof v === "number" && Number.isFinite(v);
const strings = (v: unknown) => Array.isArray(v) && v.every(text);
const bool = (v: unknown) => typeof v === "boolean";
/** Validate core identity and structure at the HTTP boundary; unknown optional fields survive. */
export function validateSnapshot(value: unknown): Snapshot {
  const bad = () => {
    throw new Error("服务快照结构无效，请检查后端响应后重试。");
  };
  if (!object(value)) return bad();
  if (value.serviceCapabilities !== undefined && !validServiceCapabilities(value.serviceCapabilities)) return bad();
  for (const key of [
    "sensors",
    "machines",
    "tasks",
    "jobs",
    "alarms",
    "operations",
    "capabilities",
  ]) {
    if (
      !Array.isArray(value[key]) ||
      value[key].length > 10000 ||
      value[key].some((v: unknown) => !object(v) || !text(v.id) || !v.id)
    )
      return bad();
    if (new Set(value[key].map((v: any) => v.id)).size !== value[key].length)
      return bad();
  }
  if (
    !text(value.updatedAt) ||
    !Number.isFinite(Date.parse(value.updatedAt)) ||
    !bool(value.jointAvailable)
  )
    return bad();
  for (const s of value.sensors) {
    if (s.deviceCapabilities !== undefined && !validDeviceCapabilities(s.deviceCapabilities)) return bad();
    if (
      ![
        "port",
        "name",
        "type",
        "machineId",
        "point",
        "rawAt",
        "featureAt",
      ].every((k) => text(s[k])) ||
      !["enabled", "online", "monitoring"].every((k) => bool(s[k])) ||
      !["baudRate", "sampleRate", "address"].every(
        (k) => finite(s[k]) && (s[k] > 0 || (s.source === "device" && s[k] === 0)),
      ) ||
      !["raw", "feature", "alternating"].includes(s.mode) ||
      !["raw", "feature"].includes(s.phase) ||
      !["none", "even", "odd"].includes(s.parity) ||
      !object(s.models)
    )
      return bad();
    if (
      ["temperature", "rms", "sound"].some(
        (k) => s[k] !== null && !finite(s[k]),
      )
    )
      return bad();
    for (const r of ["raw", "feature"]) {
      const m = s.models[r];
      if (
        !object(m) ||
        !bool(m.ready) ||
        !text(m.version) ||
        !["generic", "dedicated"].includes(m.source) ||
        !["normal", "warning", "critical", "unknown"].includes(s[`${r}Result`])
      )
        return bad();
    }
    for (const [key, allowed] of Object.entries({
      connection: ["online", "offline", "unknown"],
      acquisition: ["idle", "collecting", "waiting", "error"],
      monitoringState: ["disabled", "enabled", "paused", "unavailable"],
      rmsUnit: ["g", "m/s²"],
    })) {
      if (s[key] !== undefined && !allowed.includes(s[key])) return bad();
    }
    if (s.acquisitionReason !== undefined && !text(s.acquisitionReason))
      return bad();
    if (s.revision !== undefined && !text(s.revision)) return bad();
    if (
      s.validForMs !== undefined &&
      (!finite(s.validForMs) || s.validForMs <= 0)
    )
      return bad();
  }
  if (
    value.machines.some(
      (m: any) => !["name", "kind", "location"].every((k) => text(m[k])),
    ) ||
    value.tasks.some(
      (t: any) =>
        !text(t.name) ||
        !text(t.machineId) ||
        !strings(t.sensorIds) ||
        !bool(t.enabled) ||
        !["aggregate", "joint"].includes(t.strategy),
    )
  )
    return bad();
  for (const j of value.jobs) {
    if (
      !text(j.sensorId) ||
      !["raw", "feature", "alternating"].includes(j.mode) ||
      ![
        "queued",
        "running",
        "completed",
        "failed",
        "cancelling",
        "cancelled",
      ].includes(j.state) ||
      !finite(j.progress) ||
      j.progress < 0 ||
      j.progress > 100 ||
      !finite(j.sampleRate) ||
      j.sampleRate <= 0 ||
      !text(j.startedAt) ||
      !Number.isFinite(Date.parse(j.startedAt))
    )
      return bad();
    if (
      j.stage !== undefined &&
      ![
        "queued",
        "collecting",
        "quality",
        "training",
        "evaluating",
        "finished",
      ].includes(j.stage)
    )
      return bad();
    if (
      j.routeResults !== undefined &&
      (!object(j.routeResults) ||
        Object.entries(j.routeResults).some(
          ([r, v]) =>
            !["raw", "feature"].includes(r) ||
            !object(v) ||
            !["pending", "succeeded", "failed"].includes(v.state),
        ))
    )
      return bad();
  }
  if (
    value.capabilities.some(
      (c: any) =>
        !text(c.name) ||
        !text(c.description) ||
        !bool(c.available) ||
        !Array.isArray(c.baudRates) ||
        !c.baudRates.every(finite) ||
        !Array.isArray(c.sampleRates) ||
        !c.sampleRates.every(finite),
    )
  )
    return bad();
  if (
    value.alarms.some(
      (a: any) =>
        !["sensorId", "title", "source", "at", "detail"].every((k) =>
          text(a[k]),
        ) || !bool(a.acknowledged),
    ) ||
    value.operations.some((o: any) => !text(o.at) || !text(o.message))
  )
    return bad();
  return value as unknown as Snapshot;
}
export function validateConnectionTest(value: unknown) {
  if (!object(value) || !bool(value.success) || !text(value.message))
    throw new Error("连接测试响应无效，请重试。");
  return value as { success: boolean; message: string };
}
