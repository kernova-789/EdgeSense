import type { AcquisitionMode, Route } from "../domain";

export type DiagnosisState = "normal" | "attention" | "critical" | "pending";
export interface FaultType {
  code: string;
  label: string;
  description: string;
  group: "vibration" | "temperature" | "stability" | "other";
  axis?: "X" | "Y" | "Z";
}
export interface DiagnosticFinding {
  id: string;
  code: string;
  label?: string;
  severity: "attention" | "critical";
  summary: string;
  sources: Route[];
  evidence?: { label: string; value: string; reference?: string }[];
  advice?: string[];
  suspectedCauses?: string[];
  limitations?: string[];
}
export interface DiagnosticReport {
  sensorId: string;
  at: string;
  mode: AcquisitionMode;
  sampleRate: number;
  state: DiagnosisState;
  findings: DiagnosticFinding[];
  simulated?: boolean;
  configRevision?: string;
  modelBindings?: Partial<Record<Route, { id?: string; version: string }>>;
  modelVersion?: string;
}

/** Initial display catalog; backend codes and labels can extend or replace it. */
export const DEFAULT_FAULT_TYPES: readonly FaultType[] = [
  {
    code: "vibration.x.high",
    label: "X 轴振动超标",
    description: "X 轴幅度偏离正常工况",
    group: "vibration",
    axis: "X",
  },
  {
    code: "vibration.y.high",
    label: "Y 轴振动超标",
    description: "Y 轴幅度偏离正常工况",
    group: "vibration",
    axis: "Y",
  },
  {
    code: "vibration.z.high",
    label: "Z 轴振动超标",
    description: "Z 轴幅度偏离正常工况",
    group: "vibration",
    axis: "Z",
  },
  {
    code: "temperature.high",
    label: "温度过高",
    description: "温度超出当前工况基线",
    group: "temperature",
  },
  {
    code: "vibration.variance.high",
    label: "振动方差过大",
    description: "振动波动超出正常范围",
    group: "stability",
  },
  {
    code: "vibration.impact.high",
    label: "冲击峰值异常",
    description: "出现异常冲击或瞬时峰值",
    group: "stability",
  },
];
