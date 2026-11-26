import { request } from "./http";

export const workKinds = {
  steady: "稳态运行", start: "启动", stop: "停机", maintenance: "维修", replacement: "更换传感器", load: "工况变化",
} as const;
export interface Binding {
  sensorId: string; machineId: string; point: string; nonRotating: boolean; verification: string;
}
export interface Evaluation {
  standard: string; basis: string; channel: string; zone: string; reason: string;
  group: string; support: string; lowHz: number; highHz: number;
  boundariesMmS: [number, number, number];
  velocityMmS: number | null; sampleUs: number | null;
}
export interface WorkRecord {
  id: string; actor: string; machineId: string; kind: keyof typeof workKinds; rpm: number; loadPercent?: number; note: string; at: string;
}
export interface MonitoringState {
  bindings: Record<string, Binding>; work: WorkRecord[]; evaluations: Record<string, Evaluation[]>; writeProtected: boolean;
}
export const monitoringState = (signal?: AbortSignal) => request<MonitoringState>("/monitoring", undefined, "GET", signal);
export const serviceReadiness = () => request<{ readySensors: number; acquiringSensors: number; configuredSensors: number }>("/health/ready");
