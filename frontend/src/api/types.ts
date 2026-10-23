import type {
  AcquisitionMode,
  DiagnosticTask,
  Machine,
  ModelSource,
  Route,
  SensorConfig,
  Snapshot,
} from "../domain";
import type {
  IioOperation,
  IioWriteRequest,
  SensorTelemetry,
} from "../telemetry/types";

import type {
  DeviceIdentity,
  SupportSubmission,
  SupportTicket,
} from "../support/types";

/** Transport contract. C++ service integration is documented in /docs/API.md at the repository root. */
export interface EdgeApi {
  snapshot(): Promise<Snapshot>;
  deviceIdentity(signal?: AbortSignal): Promise<DeviceIdentity>;
  currentSupport(
    deviceId: string,
    signal?: AbortSignal,
  ): Promise<SupportTicket | null>;
  decideRemote(
    id: string,
    deviceId: string,
    sessionId: string,
    decision: "allow" | "decline",
  ): Promise<SupportTicket>;
  stopSupport(id: string, deviceId: string): Promise<SupportTicket>;
  submitSupport(input: SupportSubmission): Promise<SupportTicket>;
  supportTicket(
    id: string,
    deviceId: string,
    signal?: AbortSignal,
  ): Promise<SupportTicket>;
  telemetry(sensorId: string, signal?: AbortSignal): Promise<SensorTelemetry>;
  writeIio(
    sensorId: string,
    request: IioWriteRequest,
    signal?: AbortSignal,
  ): Promise<IioOperation>;
  iioOperation(
    sensorId: string,
    operationId: string,
    signal?: AbortSignal,
  ): Promise<IioOperation>;
  saveSensor(config: SensorConfig): Promise<Snapshot>;
  testConnection(
    config: SensorConfig,
  ): Promise<{ success: boolean; message: string }>;
  setMonitoring(sensorId: string, enabled: boolean): Promise<Snapshot>;
  startLearning(sensorId: string, mode: AcquisitionMode): Promise<Snapshot>;
  cancelLearning(jobId: string): Promise<Snapshot>;
  selectModel(
    sensorId: string,
    route: Route,
    source: ModelSource,
  ): Promise<Snapshot>;
  saveMachine(machine: Machine): Promise<Snapshot>;
  saveTask(task: DiagnosticTask): Promise<Snapshot>;
  acknowledgeAlarm(id: string): Promise<Snapshot>;
  resetDemo(): Promise<Snapshot>;
  subscribe(
    onData: (data: Snapshot) => void,
    onError: (error: unknown) => void,
  ): () => void;
}
