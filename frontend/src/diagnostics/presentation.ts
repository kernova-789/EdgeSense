import {
  canMonitor,
  routes,
  sensorHealth,
  type Sensor,
  type Snapshot,
} from "../domain";
import {
  DEFAULT_FAULT_TYPES,
  type DiagnosticReport,
  type FaultType,
} from "./types";

function validReport(report: DiagnosticReport): boolean {
  if (
    !report ||
    !["normal", "attention", "critical", "pending"].includes(report.state) ||
    !Array.isArray(report.findings)
  )
    return false;
  if (["normal", "pending"].includes(report.state) && report.findings.length)
    return false;
  if (
    ["attention", "critical"].includes(report.state) &&
    !report.findings.length
  )
    return false;
  return (
    new Set(report.findings.map((finding) => finding?.id)).size ===
      report.findings.length &&
    report.findings.every(
      (finding) =>
        finding &&
        typeof finding.id === "string" &&
        typeof finding.code === "string" &&
        typeof finding.summary === "string" &&
        ["attention", "critical"].includes(finding.severity) &&
        Array.isArray(finding.sources) &&
        (finding.evidence === undefined ||
          (Array.isArray(finding.evidence) &&
            finding.evidence.every(
              (evidence) =>
                evidence &&
                typeof evidence.label === "string" &&
                typeof evidence.value === "string",
            ))) &&
        [finding.suspectedCauses, finding.limitations].every(
          (v) =>
            v === undefined ||
            (Array.isArray(v) && v.every((x) => typeof x === "string")),
        ) &&
        (finding.advice === undefined ||
          (Array.isArray(finding.advice) &&
            finding.advice.every((advice) => typeof advice === "string"))),
    )
  );
}

export function currentDiagnosticReport(
  sensor: Sensor,
  snapshot: Snapshot,
  healthy: boolean,
  now = Date.now(),
): DiagnosticReport | undefined {
  if (
    !healthy ||
    !Number.isFinite(Date.parse(snapshot.updatedAt)) ||
    now - Date.parse(snapshot.updatedAt) < -3000 ||
    now - Date.parse(snapshot.updatedAt) >= (sensor.validForMs ?? 15000) ||
    !canMonitor(sensor) ||
    !sensor.monitoring ||
    sensorHealth(sensor, now, healthy) === "unknown"
  )
    return;
  const active = routes(sensor.mode);
  const health = sensorHealth(sensor, now, healthy);
  if (!Array.isArray(snapshot.diagnosticReports)) return;
  return snapshot.diagnosticReports
    .filter((report) => {
      if (
        !validReport(report) ||
        (report.state === "normal" && health !== "normal")
      )
        return false;
      if (
        report.configRevision !== undefined &&
        report.configRevision !== sensor.revision
      )
        return false;
      if (
        report.modelBindings &&
        active.some((r) => {
          const binding = report.modelBindings![r];
          return (
            !binding ||
            binding.version !== sensor.models[r].version ||
            (binding.id !== undefined && binding.id !== sensor.models[r].id)
          );
        })
      )
        return false;
      const age = now - Date.parse(report.at);
      return (
        report.sensorId === sensor.id &&
        report.mode === sensor.mode &&
        report.sampleRate === sensor.sampleRate &&
        Number.isFinite(age) &&
        age >= -3000 &&
        age < (sensor.validForMs ?? 15000) &&
        report.findings.every(
          (finding) =>
            finding.sources.length > 0 &&
            finding.sources.every((source) => {
              const age = now - Date.parse(sensor[`${source}At`]);
              return (
                active.includes(source) &&
                age >= -3000 &&
                age < (sensor.validForMs ?? 15000)
              );
            }),
        )
      );
    })
    .sort((a, b) => Date.parse(b.at) - Date.parse(a.at))[0];
}

export function diagnosticFaultTypes(snapshot: Snapshot): FaultType[] {
  const types = new Map(
    (Array.isArray(snapshot.faultTypes)
      ? snapshot.faultTypes
      : DEFAULT_FAULT_TYPES
    )
      .filter(
        (type) =>
          type &&
          typeof type.code === "string" &&
          typeof type.label === "string",
      )
      .map((type) => [type.code, type]),
  );
  for (const report of Array.isArray(snapshot.diagnosticReports)
    ? snapshot.diagnosticReports
    : []) {
    if (!validReport(report)) continue;
    for (const finding of report.findings)
      if (!types.has(finding.code))
        types.set(finding.code, {
          code: finding.code,
          label: finding.label || finding.code,
          description: finding.summary,
          group: "other",
        });
  }
  return [...types.values()];
}
