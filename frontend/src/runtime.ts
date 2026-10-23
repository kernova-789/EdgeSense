import {
  canMonitor,
  isModelCompatible,
  routes,
  sensorHealth,
  type Health,
  type Sensor,
  type Snapshot,
  type Machine,
} from "./domain";
import { currentDiagnosticReport } from "./diagnostics/presentation";
export interface RuntimeState {
  key: string;
  label: string;
  tone: Health;
  reason: string;
}
const state = (
  key: string,
  label: string,
  reason: string,
  tone: Health = "unknown",
): RuntimeState => ({ key, label, reason, tone });
/** Shared meanings for overview, machines, sensor cards and diagnosis. No classifier lives here. */
export function sensorRuntime(
  s: Sensor,
  data: Snapshot,
  healthy = true,
  now = Date.now(),
) {
  const snapshotAge = now - Date.parse(data.updatedAt);
  healthy =
    healthy &&
    Number.isFinite(snapshotAge) &&
    snapshotAge >= -3000 &&
    snapshotAge < (s.validForMs ?? 15000);
  const configured = !!s.type;
  const supported = data.capabilities.some(
    (c) => c.id === s.type && c.available,
  );
  const connection =
    !configured || !healthy || s.connection === "unknown"
      ? "unknown"
      : s.online && s.connection !== "offline"
        ? "online"
        : "offline";
  const acquisition =
    !configured || !s.enabled
      ? "idle"
      : connection !== "online"
        ? "error"
        : (s.acquisition ??
          (routes(s.mode).some(
            (r) =>
              now - Date.parse(s[`${r}At`]) < (s.validForMs ?? 15000) &&
              now - Date.parse(s[`${r}At`]) >= -3000,
          )
            ? "collecting"
            : "waiting"));
  const configuration = state(
    configured ? "configured" : "unconfigured",
    configured ? "已配置" : "未配置",
    configured
      ? "已指定型号；实际生效参数以设备读回为准。"
      : "请选择接口型号并关联机器与测点。",
  );
  const link = state(
    connection,
    { online: "在线", offline: "离线", unknown: "连接未知" }[connection],
    !healthy
      ? "服务断连或状态缓存过期，最后状态不能代表当前连接。"
      : connection === "offline"
        ? "配置保留，请检查供电、接线并测试连接。"
        : connection === "unknown"
          ? "尚无有效的链路状态。"
          : "服务报告接口在线。",
    connection === "online" ? "normal" : "unknown",
  );
  const capture = state(
    acquisition,
    {
      idle: "未采集",
      collecting: "采集中",
      waiting: "等待批次",
      error: "采集异常",
    }[acquisition],
    s.acquisitionReason ||
      (!s.enabled
        ? "接口已停用。"
        : acquisition === "waiting"
          ? "尚无有效批次，检查采集模式和缓冲区。"
          : acquisition === "error"
            ? "输入不可用，请检查连接与采集设置。"
            : "批次式采集不代表无间断采样。"),
    acquisition === "collecting" ? "normal" : "unknown",
  );
  const report = supported
    ? currentDiagnosticReport(s, data, healthy, now)
    : undefined;
  const health = sensorHealth(s, now, healthy);
  const result =
    health === "critical" ||
    report?.state === "critical" ||
    report?.findings.some((f) => f.severity === "critical")
      ? "critical"
      : report?.state === "attention" || !!report?.findings.length
        ? "warning"
        : health;
  const valid = !!report && report.state !== "pending";
  const reason = !configured
    ? configuration.reason
    : !supported
      ? "服务尚未开放此型号能力，请检查型号与服务支持范围。"
      : !s.enabled
        ? "接口已停用，请先启用采集。"
        : connection !== "online"
          ? link.reason
          : !s.monitoring
            ? s.monitoringState === "paused"
              ? "监测已暂停；采集仍可继续。"
              : "尚未启用监测，请选择兼容模型并启用。"
            : s.monitoringState === "unavailable"
              ? s.acquisitionReason || "监测输入不可用，请检查采集状态。"
              : !routes(s.mode).every((r) => isModelCompatible(s, r))
                ? "模型与当前采样配置不兼容，请选择模型或重新学习。"
                : !valid
                  ? "没有当前配置下的有效报告；结果可能缺失、过期或与模型绑定不匹配。"
                  : result === "normal"
                    ? "当前有效报告未见异常，不代表所有机械故障均已排除。"
                    : "查看诊断依据和相关信号，确认实际工况。";
  const monitoring = state(
    !s.monitoring
      ? s.monitoringState === "paused"
        ? "paused"
        : "disabled"
      : !healthy ||
          s.monitoringState === "unavailable" ||
          !supported ||
          !canMonitor(s) ||
          acquisition === "error" ||
          acquisition === "idle"
        ? "unavailable"
        : "enabled",
    !s.monitoring
      ? s.monitoringState === "paused"
        ? "监测暂停"
        : "未启用监测"
      : !healthy ||
          s.monitoringState === "unavailable" ||
          !supported ||
          !canMonitor(s) ||
          acquisition === "error" ||
          acquisition === "idle"
        ? "输入不可用"
        : "已启用监测",
    reason,
  );
  const diagnosis = state(
    valid ? result : "unknown",
    valid
      ? {
          normal: "正常",
          warning: "需关注",
          critical: "严重异常",
          unknown: "等待有效结果",
        }[result]
      : "等待有效结果",
    reason,
    valid ? result : "unknown",
  );
  return {
    configuration,
    connection: link,
    acquisition: capture,
    monitoring,
    diagnosis,
    valid,
  };
}
export function runtimeMachineHealth(
  m: Machine,
  data: Snapshot,
  healthy = true,
  now = Date.now(),
): Health {
  const members = data.sensors.filter((s) => s.machineId === m.id && s.enabled);
  const states = members.map(
    (s) => sensorRuntime(s, data, healthy, now).diagnosis.tone,
  );
  return states.includes("critical")
    ? "critical"
    : states.includes("warning")
      ? "warning"
      : states.length && states.every((s) => s === "normal")
        ? "normal"
        : "unknown";
}
export function runtimeSummary(
  data: Snapshot,
  healthy = true,
  now = Date.now(),
) {
  const sensors = data.sensors.map((sensor) => ({
    sensor,
    ...sensorRuntime(sensor, data, healthy, now),
  }));
  return {
    sensors,
    configured: sensors.filter((s) => s.sensor.type).length,
    online: sensors.filter(
      (s) => s.connection.key === "online" && s.sensor.enabled,
    ).length,
    enabled: sensors.filter((s) => s.sensor.monitoring).length,
    valid: sensors.filter((s) => s.valid).length,
    attention: sensors.filter((s) =>
      ["warning", "critical"].includes(s.diagnosis.tone),
    ),
    unavailable: sensors.filter(
      (s) =>
        !!s.sensor.type &&
        s.sensor.enabled &&
        (!s.valid || s.connection.key !== "online"),
    ),
  };
}
