import { validSoundBatch, type SensorTelemetry, type SoundBatch } from "./types";

export interface PendingSoundCapture {
  sensorId: string;
  revision: string;
  deviceGeneration: string;
  clientRequestId: string;
  operationId?: string;
  submittedAt: string;
}

const STORAGE_PREFIX = "edgesense.sound.pending.";

function storageKey(sensorId: string): string {
  return `${STORAGE_PREFIX}${sensorId}`;
}

export function savePendingSoundCapture(record: PendingSoundCapture) {
  try {
    window.sessionStorage.setItem(storageKey(record.sensorId), JSON.stringify(record));
  } catch {
    // ignore private browsing quota errors
  }
}

export function findPendingSoundCapture(sensorId: string): PendingSoundCapture | null {
  try {
    const raw = window.sessionStorage.getItem(storageKey(sensorId));
    if (!raw) return null;
    const parsed = JSON.parse(raw) as Partial<PendingSoundCapture>;
    if (
      parsed &&
      parsed.sensorId === sensorId &&
      typeof parsed.revision === "string" &&
      typeof parsed.deviceGeneration === "string" &&
      typeof parsed.clientRequestId === "string" &&
      typeof parsed.submittedAt === "string"
    ) {
      return parsed as PendingSoundCapture;
    }
    return null;
  } catch {
    return null;
  }
}

export function clearPendingSoundCapture(sensorId: string) {
  try {
    window.sessionStorage.removeItem(storageKey(sensorId));
  } catch {
    // ignore
  }
}

export function pendingSoundCaptureMatches(
  pending: PendingSoundCapture,
  telemetry: SensorTelemetry,
): boolean {
  return (
    pending.sensorId === telemetry.sensorId &&
    pending.revision === telemetry.revision &&
    pending.deviceGeneration === (telemetry.deviceGeneration || "")
  );
}

export function matchingSoundBatch(
  pending: PendingSoundCapture,
  telemetry: SensorTelemetry,
): SoundBatch | null {
  const batch = telemetry.soundBatch;
  if (!batch || !validSoundBatch(batch)) return null;
  if (pending.operationId && batch.operationId === pending.operationId) return batch;
  if (batch.at >= pending.submittedAt && pendingSoundCaptureMatches(pending, telemetry)) {
    return batch;
  }
  return null;
}

/** Export every validated sample; display decimation never changes this data. */
export function soundCsv(sensorId: string, batch: SoundBatch): string {
  const metadata = {
    sensorId,
    source: "device",
    batchId: batch.id,
    operationId: batch.operationId,
    revision: batch.revision,
    deviceGeneration: batch.deviceGeneration,
    completedAt: batch.at,
    timeBasis: batch.timeBasis,
    sampleRateHz: batch.sampleRate,
    unit: batch.unit,
    sourceClock: batch.sourceClock,
    firstIioTimestampNs: batch.firstIioTimestampNs,
    lastIioTimestampNs: batch.lastIioTimestampNs,
    complete: batch.complete,
    ...Object.fromEntries(
      Object.entries(batch.quality).map(([key, value]) => [`quality.${key}`, value]),
    ),
  };
  return (
    Object.entries(metadata)
      .map(([key, value]) => `# ${key}=${String(value).replace(/[\r\n]/g, " ")}`)
      .concat(
        "sample_index,relative_time_s,count",
        batch.samples.map((sample, index) => `${index},${index / batch.sampleRate},${sample}`),
      )
      .join("\n") + "\n"
  );
}
