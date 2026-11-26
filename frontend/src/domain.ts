import { BAUD_RATES } from "./telemetry/iio";
import type { DeviceCapabilities, ServiceCapabilities } from "./capabilities";
import type { DiagnosticReport, FaultType } from "./diagnostics/types";
import type { Evaluation } from "./api/monitoring";

export type AcquisitionMode = "raw" | "feature" | "alternating";
export type Route = "raw" | "feature";
export type Health = "normal" | "warning" | "critical" | "unknown";
export type ModelSource = "generic" | "dedicated";
export interface ModelBinding {
  source: ModelSource;
  version: string;
  ready: boolean;
  sampleRate?: number;
  learnedAt?: string;
  id?: string;
}
export interface Sensor {
  id: string;
  /** Opaque service configuration revision; independent of the physical port. */
  revision?: string;
  validForMs?: number;
  deviceCapabilities?: DeviceCapabilities;
  vibrationEvaluations?: Evaluation[];
  connection?: "online" | "offline" | "unknown";
  acquisition?: "idle" | "collecting" | "waiting" | "error";
  acquisitionReason?: string;
  port: string;
  name: string;
  type: string;
  machineId: string;
  point: string;
  enabled: boolean;
  baudRate: number;
  sampleRate: number;
  mode: AcquisitionMode;
  address: number;
  parity: "none" | "odd" | "even";
  online: boolean;
  monitoring: boolean;
  monitoringState?: "disabled" | "enabled" | "paused" | "unavailable";
  phase: Route;
  temperature: number | null;
  rms: number | null;
  rmsUnit?: "g" | "m/s²";
  sound: number | null;
  rawResult: Health;
  featureResult: Health;
  rawAt: string;
  featureAt: string;
  models: Record<Route, ModelBinding>;
}
export type SensorConfig = Pick<
  Sensor,
  | "id"
  | "revision"
  | "name"
  | "type"
  | "machineId"
  | "point"
  | "enabled"
  | "baudRate"
  | "sampleRate"
  | "mode"
  | "address"
  | "parity"
>;
export interface Machine {
  id: string;
  name: string;
  kind: string;
  location: string;
  ratedPowerKw?: number;
  ratedRpm?: number;
}
export interface DiagnosticTask {
  id: string;
  name: string;
  machineId: string;
  sensorIds: string[];
  strategy: "aggregate" | "joint";
  enabled: boolean;
}
export interface LearningJob {
  id: string;
  sensorId: string;
  mode: AcquisitionMode;
  state:
    | "queued"
    | "running"
    | "completed"
    | "failed"
    | "cancelling"
    | "cancelled";
  stage?:
    | "queued"
    | "collecting"
    | "quality"
    | "training"
    | "evaluating"
    | "finished";
  message?: string;
  retryable?: boolean;
  routeResults?: Partial<
    Record<
      Route,
      {
        state: "pending" | "succeeded" | "failed";
        modelId?: string;
        error?: string;
      }
    >
  >;
  qualitySummary?: string;
  evaluationSummary?: string;
  progress: number;
  startedAt: string;
  sampleRate: number;
}
export interface Alarm {
  id: string;
  sensorId: string;
  title: string;
  source: string;
  at: string;
  acknowledged: boolean;
  detail: string;
  condition?: "active" | "recovered" | "unknown";
  severity?: "warning" | "critical";
  firstAt?: string;
  lastAt?: string;
  recoveredAt?: string;
  occurrences?: number;
  note?: string;
  startUs?: number;
  endUs?: number;
  dataType?: string;
}
export interface Operation {
  id: string;
  at: string;
  message: string;
  actor?: string;
  state?: "pending" | "succeeded" | "failed" | "unknown";
  readback?: Record<string, { value: string; at: string }>;
}
export interface Snapshot {
  sensors: Sensor[];
  machines: Machine[];
  tasks: DiagnosticTask[];
  jobs: LearningJob[];
  alarms: Alarm[];
  operations: Operation[];
  capabilities: SensorCapability[];
  updatedAt: string;
  jointAvailable: boolean;
  diagnosticReports?: DiagnosticReport[];
  faultTypes?: FaultType[];
  serviceCapabilities?: ServiceCapabilities;
}
export interface SensorCapability {
  id: string;
  name: string;
  description: string;
  available: boolean;
  baudRates: number[];
  sampleRates: number[];
  channels?: { key: string; label: string; unit: string }[];
  features?: {
    rawWaveform: boolean;
    featureHistory: boolean;
    soundFeatures: boolean;
  };
}

export const capabilities: SensorCapability[] = [
  {
    id: "xyzs",
    name: "SSF-MEMS-XYZS",
    description: "三轴温振声传感器",
    available: true,
    baudRates: [...BAUD_RATES],
    features: { rawWaveform: true, featureHistory: true, soundFeatures: true },
    sampleRates: [
      533.34, 888.9, 1066.68, 1333.35, 2666.7, 2963, 5333.4, 8889, 13333.5,
      26667,
    ],
  },
  {
    id: "xyz",
    name: "SSF-MEMS-XYZ",
    description: "三轴温振传感器 · 待接入",
    available: false,
    baudRates: [],
    sampleRates: [],
  },
];
export const modeLabels: Record<AcquisitionMode, string> = {
  raw: "原始振动",
  feature: "特征数据",
  alternating: "两种交替",
};
export const routeLabels: Record<Route, string> = {
  raw: "原始振动",
  feature: "特征数据",
};
export const healthLabels: Record<Health, string> = {
  normal: "正常",
  warning: "需关注",
  critical: "严重异常",
  unknown: "等待有效结果",
};
export function routes(mode: AcquisitionMode): Route[] {
  return mode === "alternating" ? ["raw", "feature"] : [mode];
}
export function sensorConfig(s: Sensor): SensorConfig {
  const {
    id,
    revision,
    name,
    type,
    machineId,
    point,
    enabled,
    baudRate,
    sampleRate,
    mode,
    address,
    parity,
  } = s;
  return {
    id,
    revision,
    name,
    type,
    machineId,
    point,
    enabled,
    baudRate,
    sampleRate,
    mode,
    address,
    parity,
  };
}
export function validateConfig(
  c: SensorConfig,
  supported = capabilities,
): string | null {
  const capability = supported.find((x) => x.id === c.type && x.available);
  if (!capability) return "请先选择当前支持的传感器型号。";
  if (!c.name.trim()) return "请填写传感器名称。";
  if (!capability.baudRates.includes(c.baudRate))
    return "该型号不支持所选波特率。";
  if (!capability.sampleRates.includes(c.sampleRate))
    return "该型号不支持所选采样率。";
  if (!["raw", "feature", "alternating"].includes(c.mode))
    return "请选择有效的采集模式。";
  if (!Number.isInteger(c.address) || c.address < 1 || c.address > 247)
    return "设备地址必须为 1–247 的整数。";
  if (!["none", "odd", "even"].includes(c.parity))
    return "请选择有效的校验位。";
  if (c.parity !== "none" && c.mode !== "feature")
    return "当前驱动在奇偶校验模式下只支持特征采集。";
  return null;
}
export function isModelCompatible(s: Sensor, route: Route): boolean {
  const model = s.models[route];
  return model.ready && (route !== "raw" || model.sampleRate === s.sampleRate);
}
export function canMonitor(s: Sensor): boolean {
  return (
    s.enabled &&
    s.online &&
    !!s.type &&
    routes(s.mode).every((route) => isModelCompatible(s, route))
  );
}
export function sensorHealth(
  s: Sensor,
  now = Date.now(),
  transportHealthy = true,
): Health {
  if (
    !transportHealthy ||
    !s.enabled ||
    !s.online ||
    !s.monitoring ||
    ["disabled", "paused", "unavailable"].includes(
      s.monitoringState ?? "enabled",
    ) ||
    ["offline", "unknown"].includes(s.connection ?? "online") ||
    ["idle", "error"].includes(s.acquisition ?? "collecting")
  )
    return "unknown";
  const active = routes(s.mode);
  const fresh = (r: Route) => {
    const age = now - new Date(s[`${r}At`]).getTime();
    return (
      isModelCompatible(s, r) &&
      !!s[`${r}At`] &&
      age >= -3000 &&
      age < (s.validForMs ?? 15000)
    );
  };
  if (active.some((r) => fresh(r) && s[`${r}Result`] === "critical"))
    return "critical";
  if (active.some((r) => fresh(r) && s[`${r}Result`] === "warning"))
    return "warning";
  if (active.every((r) => fresh(r) && s[`${r}Result`] === "normal"))
    return "normal";
  return "unknown";
}
export function machineHealth(
  machine: Machine,
  sensors: Sensor[],
  transportHealthy = true,
): Health {
  if (!transportHealthy) return "unknown";
  const members = sensors.filter(
    (s) => s.machineId === machine.id && s.enabled,
  );
  if (members.some((s) => sensorHealth(s) === "critical")) return "critical";
  if (members.some((s) => sensorHealth(s) === "warning")) return "warning";
  if (members.length && members.every((s) => sensorHealth(s) === "normal"))
    return "normal";
  return "unknown";
}
export function formatTime(value: string, date = false): string {
  if (!value || !Number.isFinite(Date.parse(value))) return "尚无数据";
  return new Intl.DateTimeFormat("zh-CN", {
    timeZone: "Asia/Shanghai",
    ...(date ? ({ month: "2-digit", day: "2-digit" } as const) : {}),
    hour: "2-digit",
    minute: "2-digit",
    second: "2-digit",
    hour12: false,
  }).format(new Date(value));
}

export const activeLearning = (job: LearningJob) =>
  ["queued", "running", "cancelling"].includes(job.state);
export function learningStage(job: LearningJob): string {
  if (job.state === "failed") return "学习失败";
  if (job.state === "cancelled") return "已取消";
  if (job.state === "cancelling") return "取消中，等待服务确认";
  if (job.state === "completed") return "学习完成";
  if (!job.stage)
    return job.state === "queued" ? "等待执行" : "服务未提供当前阶段";
  return {
    queued: "等待执行",
    collecting: "采集正常工况数据",
    quality: "检查数据质量",
    training: "训练专用模型",
    evaluating: "评估模型",
    finished: "等待任务完成确认",
  }[job.stage ?? "queued"];
}
export function learningRouteReady(job: LearningJob, route: Route): boolean {
  return (
    routes(job.mode).includes(route) &&
    (job.routeResults
      ? job.routeResults[route]?.state === "succeeded"
      : job.state === "completed")
  );
}

/** Legacy snapshot RMS uses g; charts and telemetry use SI acceleration. */
export const accelerationSI = (s: Sensor) =>
  s.rms !== null && Number.isFinite(s.rms)
    ? s.rms * (s.rmsUnit === "m/s²" ? 1 : 9.80665)
    : null;
