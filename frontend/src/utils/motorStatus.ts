import { zoneScaleMax } from "./format";
import type { AppSnapshot, Machine, SensorSummary, VibrationEvaluation, WorkRecord } from "../api/types";

export const motorLabels = {
  all: "全部", warning: "需关注", alarm: "告警", normal: "正常", unknown: "数据不足", stopped: "停机",
};

function validZone(e: VibrationEvaluation) {
  const [a, b, c] = e.boundariesMmS;
  return /^[ABCD]$/.test(e.zone) && e.velocityMmS != null && Number.isFinite(e.velocityMmS)
    && e.velocityMmS >= 0 && a > 0 && b > a && c > b && Number.isFinite(c);
}

function strongestReading(sensors: SensorSummary[]) {
  const readings = sensors.flatMap(sensor => sensor.vibrationEvaluations.filter(validZone)
    .map(ev => ({ sensor, ev, value: ev.velocityMmS! })));
  // Compare zones first. Different mounting points may use different limits.
  const best = readings.sort((a, b) => b.ev.zone.localeCompare(a.ev.zone) || b.value - a.value)[0];
  if (!best) return;
  const [a, b, c] = best.ev.boundariesMmS;
  const max = zoneScaleMax(best.ev);
  const pct = (v: number) => (100 * v / max) + "%";
  return { ...best, scale: { "--ab": pct(a), "--bc": pct(b), "--cd": pct(c), "--value": pct(best.value) } };
}

export function motorStatus(machine: Machine, snapshot: AppSnapshot, work: WorkRecord | undefined, disconnected: boolean) {
  const sensors = snapshot.sensors.filter(s => s.machineId === machine.id);
  const missing = sensors.find(s => !s.online || !s.featureFresh);
  const stopped = work?.kind === "stop" || work?.kind === "maintenance";
  const current = sensors.filter(s => s.online && s.featureFresh);
  const reading = disconnected || stopped ? undefined : strongestReading(current);
  const alarms = snapshot.alarms.filter(a => a.condition === "active" && a.eventType !== "offline" && a.eventType !== "stale"
    && sensors.some(s => s.id === a.sensorId));
  const alarm = alarms.find(a => a.severity === "critical") ?? alarms[0];
  const incomplete = sensors.some(s => !s.vibrationEvaluations.length || !s.vibrationEvaluations.every(validZone));
  const reason = disconnected ? "后端连接中断" : !sensors.length ? "尚未绑定测点"
    : missing ? missing.port + (missing.online ? " 特征数据已过期" : " 离线")
    : stopped ? (work.kind === "maintenance" ? "已登记维护" : "已登记停机")
    : incomplete ? "振动评估条件不完整" : "";

  function status(): Exclude<keyof typeof motorLabels, "all"> {
    if (disconnected) return "unknown";
    if (alarm?.severity === "critical" || reading?.ev.zone === "D") return "alarm";
    if (alarm || reading?.ev.zone === "C") return "warning";
    if (stopped) return "stopped";
    return reason ? "unknown" : "normal";
  }

  const state = status();
  return { machine, work, sensors, missing, reading: state === "unknown" ? undefined : reading, reason, alarm, status: state };
}
