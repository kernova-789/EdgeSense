import type { SensorModel } from "../telemetry/iio";
import type {
  AcquisitionState,
  ApiErrorInfo,
  DeviceCapabilities,
  DeviceOperation,
  IioOperationRequest,
  OperationReadbackEntry,
  SensorTelemetry,
  ServiceCapabilities,
  WaveformStatus,
} from "../telemetry/types";

export interface VibrationEvaluation {
  standard: string;
  basis: string;
  group: string;
  support: string;
  channel: string;
  lowHz: number;
  highHz: number;
  boundariesMmS: [number, number, number];
  zone: string; // "A" | "B" | "C" | "D" | "?"
  reason: string;
  velocityMmS: number | null;
  sampleUs: number | null;
}

export interface Machine {
  id: string;
  name: string;
  kind: string;
  location: string;
  ratedPowerKw?: number;
  ratedRpm?: number;
}

export interface SensorBinding {
  sensorId: string;
  machineId: string;
  point: string;
  nonRotating: boolean;
  verification: string;
  atUs?: number;
}

export type WorkKind = "steady" | "start" | "stop" | "maintenance" | "replacement" | "load";

export interface WorkRecord {
  id: string;
  machineId: string;
  kind: WorkKind;
  rpm: number;
  loadPercent?: number;
  note: string;
  actor: string;
  at: string;
  atUs?: number;
}

export interface MonitoringState {
  machines: Machine[];
  bindings: Record<string, SensorBinding>;
  work: WorkRecord[];
  evaluations: Record<string, VibrationEvaluation[]>;
  writeProtected: boolean;
}

export interface AlarmRecord {
  id: string;
  ruleKey?: string;
  eventType?: string;
  sensorId: string;
  dataType?: string;
  title: string;
  source: string;
  detail: string;
  basis?: string;
  at: string;
  startUs?: number;
  endUs?: number;
  condition: "active" | "recovered" | "unknown";
  recoveredAt?: string;
  acknowledged: boolean;
  confirmedBy?: string;
  confirmedAtUs?: number;
  note?: string;
  severity: "warning" | "critical";
}

export interface AuditOperation {
  id: string;
  at: string;
  message: string;
  actor?: string;
  operationId?: string;
  sensorId?: string;
  state?: "pending" | "succeeded" | "failed" | "unknown";
  readback?: Record<string, OperationReadbackEntry>;
}

export interface SensorSummary {
  id: string;
  name: string;
  port: string;
  model: SensorModel;
  revision: string;
  deviceGeneration: string;
  receivedAt: string;
  validForMs: number;
  online: boolean;
  machineId: string;
  point: string;
  baudRate: number | null;
  sampleRate: number | null;
  error: ApiErrorInfo | null;
  acquisition: AcquisitionState | null;
  configurationBusy: boolean;
  deviceCapabilities: DeviceCapabilities;
  temperatureC: number | null;
  accelRmsMax: number | null;
  velocityRmsMax: number | null;
  soundRmsDb: number | null;
  featureFresh: boolean;
  featureAt: string;
  featureAgeMs: number | null;
  rawStreaming: boolean;
  rawBusy: boolean;
  rawBatchAt: string;
  rawBatchSamples: number | null;
  rawStatus: WaveformStatus | null;
  rawStreamError: ApiErrorInfo | null;
  soundStreaming: boolean;
  soundBusy: boolean;
  soundBatchAt: string;
  soundStatus: WaveformStatus | null;
  soundStreamError: ApiErrorInfo | null;
  vibrationEvaluations: VibrationEvaluation[];
}

export interface AppSnapshot {
  updatedAt: string;
  serviceCapabilities: ServiceCapabilities;
  sensors: SensorSummary[];
  machines: Machine[];
  alarms: AlarmRecord[];
  operations: AuditOperation[];
}

export interface HealthLive {
  status: string;
  readOnly: boolean;
  featureCapture: boolean;
  rawCapture: boolean;
  soundCapture: boolean;
  configuration: boolean;
  historyStorage: boolean;
}

export interface HealthReady extends HealthLive {
  readySensors: number;
  acquiringSensors: number;
  configuredSensors: number;
  httpStatus: number;
}

export interface HistoryStatus {
  enabled: boolean;
  directory: string;
  exportDirectory: string | null;
  retentionSeconds: number | null;
  backupSupported: boolean;
  space: {
    databaseBytes: number;
    walBytes: number;
    reusableBytes: number;
    freeBytes: number;
  };
  batchState: {
    initialized: boolean;
    acceptsCreatedAtFromUs: number;
    recordTimeFromUs: number;
    storedReceipts: number;
  };
  ledger: {
    enqueuedBatches: number;
    committedBatches: number;
    replayedBatches: number;
    insertedRecords: number;
    duplicateRecords: number;
    busyRetries: number;
    droppedBatches: number;
    failedBatches: number;
    queuedBatches: number;
    queuedBytes: number;
    maintenanceRuns: number;
    recordsDeleted: number;
    eventsDeleted: number;
    receiptsDeleted: number;
    lastError: ApiErrorInfo | null;
  };
}

export interface HistorySeries {
  sensorId: string;
  dataType: string;
  unit: string;
  startUs: number;
  endUs: number;
  records: number;
  blocks: number;
  encoding: string;
}

export interface HistoryRecord {
  id: string;
  sensorId: string;
  dataType: string;
  unit: string;
  timestampUs: number;
  durationUs: number;
  quality: number;
  kind: "scalar" | "block" | "missing";
  sampleRateHz: number | null;
  encoding: string | null;
  source: string;
  batchId: string;
  blockBytes: number;
  value?: number | null;
  sampleCount?: number;
  channelCount?: number;
  channels?: Array<{ name: string; scale: number; offset: number; unit: string }>;
  samples?: Array<number | number[] | null> | null;
  samplesOmitted?: boolean;
}

export interface HistoryPage<T> {
  hasMore: boolean;
  nextCursor: string | null;
  items: T[];
}

// Replay 游标只能与第一页完全相同的查询条件一起使用。
export function nextQuery<Q extends RecordQuery | EventQuery>(query: Q, page: HistoryPage<unknown>) {
  return page.hasMore && page.nextCursor ? { ...query, cursor: page.nextCursor } : null;
}

export interface HistoryPlot {
  recordsScanned: number;
  samplesVisited: number;
  estimatedSampleTimes: boolean;
  gaps: Array<{ startUs: number; endUs: number }>;
  channels: Array<{
    channel: string;
    unit: string;
    buckets: Array<{
      startUs: number;
      endUs: number;
      minimum: { timestampUs: number; value: number } | null;
      maximum: { timestampUs: number; value: number } | null;
      hasInvalidSamples: boolean;
    }>;
  }>;
}

export interface HistoryOverview {
  startUs: number;
  endUs: number;
  coverage: number | null;
  anomalyCount: number;
  anomalyDurationUs: number;
  series: Array<{
    sensorId: string;
    dataType: string;
    unit: string;
    coverage: number | null;
    anomalyCount: number;
    anomalyDurationUs: number;
    trend: Array<{
      startUs: number;
      endUs: number;
      valid: number;
      excluded: number;
      blocks: number;
      minimum: number | null;
      maximum: number | null;
      mean: number | null;
    }>;
  }>;
}

export type ReplayAssessment = "unassessed" | "normal" | "warning" | "abnormal" | "insufficient";
export type ReplaySeverity = "info" | "warning" | "critical";

export interface ReplayEvent {
  id: string;
  sensorId: string;
  dataType: string;
  startUs: number;
  endUs: number;
  assessment: ReplayAssessment;
  severity: ReplaySeverity;
  eventType: string;
  description: string;
  source: string;
  modelVersion: string;
  confidence: number | null;
  revision: number;
  previousRevision: number;
  action: string;
  revoked: boolean;
  confirmed: boolean;
  confirmedAtUs: number | null;
  confirmedBy: string;
  note: string;
  operation: {
    requestId: string;
    timestampUs: number;
    actor: string;
    reason: string;
  };
}

export interface ReplayEventsPage extends HistoryPage<ReplayEvent> {
  summary: {
    total: number;
    active: number;
    revoked: number;
    confirmed: number;
    unconfirmed: number;
    activeRiskCount: number;
    activeRiskDurationUs: number;
  };
}

export interface CreateReplayEventPayload {
  id: string;
  sensorId: string;
  dataType?: string;
  startUs: number;
  endUs: number;
  assessment: ReplayAssessment;
  severity: ReplaySeverity;
  eventType: string;
  description?: string;
  source: string;
  requestId: string;
  actor: string;
  reason: string;
}

export interface ReviseReplayEventPayload extends Omit<CreateReplayEventPayload, "id"> {
  expectedRevision: number;
}

export interface MaintainResult {
  recordsDeleted: number;
  eventsDeleted: number;
  receiptsDeleted: number;
  checkpointBusy: boolean;
  cleanupComplete: boolean;
  cleanupMessage: string;
}

export interface SliceResult {
  outputFile: string;
  sliceDatabaseId: string;
  recordsExported: number;
  eventsExported: number;
  fileBytes: number;
}

export interface BackupResult {
  directory: string;
  backupId: string;
  sha256: string;
  bytes: number;
  records: number;
  effectiveEvents: number;
  verified: boolean;
  elapsedMs: number;
}

export interface HistoryWindow {
  startUs: number;
  endUs: number;
  sensorId?: string;
}

export interface RecordQuery extends HistoryWindow {
  dataType?: string;
  unit?: string;
  batchId?: string;
  order?: "asc" | "desc";
  includePayload?: boolean;
  limit?: number;
  cursor?: string | null;
}

export interface EventQuery extends HistoryWindow {
  lifecycle?: "active" | "revoked" | "all";
  limit?: number;
  cursor?: string | null;
}

export type EventUpdate = Pick<CreateReplayEventPayload, "requestId" | "actor" | "reason"> & {
  expectedRevision: number;
};

type EventResult = { duplicate: boolean; event: ReplayEvent };

export interface EdgeClient extends HistoryClient {
  readonly isMock: boolean;
  snapshot(signal?: AbortSignal): Promise<AppSnapshot>;
  telemetry(sensorId: string, signal?: AbortSignal): Promise<SensorTelemetry>;
  submitIioOperation(
    sensorId: string,
    payload: IioOperationRequest,
    signal?: AbortSignal,
  ): Promise<DeviceOperation>;
  getIioOperation(
    sensorId: string,
    operationId: string,
    signal?: AbortSignal,
  ): Promise<DeviceOperation>;
  healthLive(signal?: AbortSignal): Promise<HealthLive>;
  healthReady(signal?: AbortSignal): Promise<HealthReady>;
  monitoringState(signal?: AbortSignal): Promise<MonitoringState>;
  saveMachine(machine: Partial<Machine> & { name: string; kind: string }): Promise<AppSnapshot>;
  saveBinding(binding: SensorBinding): Promise<AppSnapshot>;
  recordWork(work: {
    machineId: string;
    kind: WorkKind;
    rpm?: number;
    loadPercent?: number;
    note?: string;
  }): Promise<AppSnapshot>;
  acknowledgeAlarm(alarmId: string, note: string): Promise<AppSnapshot>;
}

export interface HistoryClient {
  historyStatus(signal?: AbortSignal): Promise<HistoryStatus>;
  historySeries(sensorId?: string, signal?: AbortSignal): Promise<HistorySeries[]>;
  historyPlot(
    query: { sensorId: string; dataType: string; unit: string; startUs: number; endUs: number },
    expectedIntervalUs: number,
    buckets?: number,
    signal?: AbortSignal,
  ): Promise<HistoryPlot>;
  historyRecords(query: RecordQuery, signal?: AbortSignal): Promise<HistoryPage<HistoryRecord>>;
  historyBatch(row: HistoryRecord, signal?: AbortSignal): Promise<HistoryRecord>;
  historyOverview(query: HistoryWindow, signal?: AbortSignal): Promise<HistoryOverview>;
  historyEvents(query: EventQuery, signal?: AbortSignal): Promise<ReplayEventsPage>;
  createHistoryEvent(payload: CreateReplayEventPayload): Promise<EventResult>;
  reviseHistoryEvent(
    eventId: string,
    payload: ReviseReplayEventPayload,
  ): Promise<EventResult>;
  confirmHistoryEvent(
    eventId: string,
    payload: EventUpdate & { confirmed: boolean; note?: string },
  ): Promise<EventResult>;
  noteHistoryEvent(
    eventId: string,
    payload: EventUpdate & { note: string },
  ): Promise<EventResult>;
  revokeHistoryEvent(
    eventId: string,
    payload: EventUpdate,
  ): Promise<EventResult>;
  historyEventEvidence(eventId: string, limit?: number, signal?: AbortSignal): Promise<HistoryPage<HistoryRecord>>;
  maintainHistory(): Promise<MaintainResult>;
  exportHistorySlice(payload: {
    fileName: string;
    startUs: number;
    endUs: number;
    sensorId?: string;
    includeEvents?: boolean;
    buildAggregates?: boolean;
  }): Promise<SliceResult>;
  createHistoryBackup(name: string): Promise<BackupResult>;
}

export function extractWaveformChannels(batch: HistoryRecord) {
  const rate = batch.sampleRateHz;
  if (
    !batch.samples?.length ||
    !batch.channels?.length ||
    !rate ||
    !Number.isFinite(rate) ||
    rate <= 0 ||
    batch.quality !== 0
  ) {
    return [];
  }
  return batch.channels.flatMap((channel, index) => {
    if (!Number.isFinite(channel.scale) || !Number.isFinite(channel.offset)) return [];
    const values = batch.samples!.map((frame) => {
      const value = Array.isArray(frame) ? frame[index] : index === 0 ? frame : null;
      return typeof value === "number" ? value * channel.scale + channel.offset : NaN;
    });
    return values.every(Number.isFinite) ? [{ ...channel, values }] : [];
  });
}
