import type { SoundBatch } from "./types";

/** Export every validated sample; display decimation never changes this data. */
export function soundCsv(sensorId: string, batch: SoundBatch): string {
  const metadata = {
    sensorId, source: "device", batchId: batch.id, operationId: batch.operationId, revision: batch.revision,
    deviceGeneration: batch.deviceGeneration, completedAt: batch.at, timeBasis: batch.timeBasis,
    sampleRateHz: batch.sampleRate, unit: batch.unit, sourceClock: batch.sourceClock,
    firstIioTimestampNs: batch.firstIioTimestampNs, lastIioTimestampNs: batch.lastIioTimestampNs,
    complete: batch.complete, ...Object.fromEntries(Object.entries(batch.quality).map(([key, value]) => [`quality.${key}`, value])),
  };
  return Object.entries(metadata).map(([key, value]) => `# ${key}=${String(value).replace(/[\r\n]/g, " ")}`)
    .concat("sample_index,relative_time_s,count",
      batch.samples.map((sample, index) => `${index},${index / batch.sampleRate},${sample}`)).join("\n") + "\n";
}
