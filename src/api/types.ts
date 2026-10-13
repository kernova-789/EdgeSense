import type {
  AcquisitionMode,
  DiagnosticTask,
  Machine,
  ModelSource,
  Route,
  SensorConfig,
  Snapshot,
} from "../domain";

/** Transport contract. C++ service integration is documented in docs/API.md. */
export interface EdgeApi {
  snapshot(): Promise<Snapshot>;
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
