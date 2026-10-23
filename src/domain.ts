import { BAUD_RATES } from "./telemetry/iio";
import type { DiagnosticReport, FaultType } from "./diagnostics/types";

export type AcquisitionMode = "raw" | "feature" | "alternating";
export type Route = "raw" | "feature";
export type Health = "normal" | "warning" | "unknown";
export type ModelSource = "generic" | "dedicated";
export interface ModelBinding {
  source: ModelSource;
  version: string;
  ready: boolean;
  sampleRate?: number;
  learnedAt?: string;
}
export interface Sensor {
  id: string;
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
  phase: Route;
  temperature: number;
  rms: number;
  sound: number;
  rawResult: Health;
  featureResult: Health;
  rawAt: string;
  featureAt: string;
  models: Record<Route, ModelBinding>;
}
export type SensorConfig = Pick<
  Sensor,
  | "id"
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
  state: "running" | "completed" | "cancelled";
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
}
export interface Operation {
  id: string;
  at: string;
  message: string;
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
}
export interface SensorCapability {
  id: string;
  name: string;
  description: string;
  available: boolean;
  baudRates: number[];
  sampleRates: number[];
}

export const capabilities: SensorCapability[] = [
  {
    id: "xyzs",
    name: "SSF-MEMS-XYZS",
    description: "三轴温振声传感器",
    available: true,
    baudRates: [...BAUD_RATES],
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
  warning: "偏离正常",
  unknown: "等待数据",
};
export function routes(mode: AcquisitionMode): Route[] {
  return mode === "alternating" ? ["raw", "feature"] : [mode];
}
export function sensorConfig(s: Sensor): SensorConfig {
  const {
    id,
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
  if (!transportHealthy || !s.enabled || !s.online || !s.monitoring)
    return "unknown";
  const active = routes(s.mode);
  const fresh = (r: Route) => {
    const age = now - new Date(s[`${r}At`]).getTime();
    return (
      isModelCompatible(s, r) && !!s[`${r}At`] && age >= -3000 && age < 15000
    );
  };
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
  if (members.some((s) => sensorHealth(s) === "warning")) return "warning";
  if (members.length && members.every((s) => sensorHealth(s) === "normal"))
    return "normal";
  return "unknown";
}
export function formatTime(value: string, date = false): string {
  if (!value) return "尚无数据";
  return new Intl.DateTimeFormat("zh-CN", {
    timeZone: "Asia/Shanghai",
    ...(date ? ({ month: "2-digit", day: "2-digit" } as const) : {}),
    hour: "2-digit",
    minute: "2-digit",
    second: "2-digit",
    hour12: false,
  }).format(new Date(value));
}
