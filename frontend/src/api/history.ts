import { request } from "./http";

export interface HistorySeries { sensorId: string; dataType: string; unit: string; startUs: number; endUs: number; blocks: number }
export interface HistoryRecord {
  id: string; batchId: string; sensorId: string; dataType: string; unit: string;
  timestampUs: number; durationUs: number; sampleRateHz: number | null; quality: number;
  kind: "block" | "scalar" | "missing";
  channels?: { name: string; unit: string; scale: number; offset: number }[];
  samples?: (number | number[] | null)[] | null;
  source: string;
}
interface Page<T> { items: T[]; nextCursor: string | null }
interface Range { startUs: number; endUs: number }
export interface HistoryPlot {
  gaps: Range[];
  channels: { channel: string; unit: string; buckets: (Range & {
    minimum: { value: number } | null; maximum: { value: number } | null; hasInvalidSamples: boolean;
  })[] }[];
}
interface SeriesQuery extends Range { sensorId: string; dataType: string; unit: string }
function get<T>(route: string, params: Record<string, string | number>, signal?: AbortSignal) {
  return request<T>(`/history/${route}?${new URLSearchParams(Object.entries(params).map(([k, v]) => [k, String(v)]))}`, undefined, "GET", signal);
}
export async function historySeries(sensorId: string, signal?: AbortSignal): Promise<HistorySeries[]> {
  const series: HistorySeries[] = [];
  let cursor: string | null = null;
  do {
    const page: Page<HistorySeries> = await get("series", { limit: 200, ...(cursor ? { cursor } : {}) }, signal);
    series.push(...page.items.filter(row => row.sensorId === sensorId));
    cursor = page.nextCursor;
  } while (cursor);
  return series;
}
export const historyPlot = (query: SeriesQuery, expectedIntervalUs: number, signal: AbortSignal) =>
  get<HistoryPlot>("plot", { ...query, expectedIntervalUs, buckets: 180 }, signal);
export const historyRecords = (query: SeriesQuery, cursor: string | null, signal: AbortSignal) =>
  get<Page<HistoryRecord>>("records", { ...query, order: "desc", limit: 30, includePayload: "false", ...(cursor ? { cursor } : {}) }, signal);
export async function historyBatch(row: HistoryRecord, signal: AbortSignal) {
  const page = await get<Page<HistoryRecord>>("records", { sensorId: row.sensorId, dataType: row.dataType, unit: row.unit,
    startUs: row.timestampUs, endUs: row.timestampUs + 1, batchId: row.batchId, limit: 1 }, signal);
  const found = page.items.find(record => record.id === row.id);
  if (!found?.samples?.length) throw new Error("完整波形不可用，可能已过保留期或样本质量无效。");
  return found;
}
export const historySlice = (body: SeriesQuery & { fileName: string }) => request<{ outputFile: string; fileBytes: number }>("/history/slices", body);
export const storageStatus = () => get<{
  space: { databaseBytes: number; walBytes: number; freeBytes: number };
  ledger: { committedBatches: number; droppedBatches: number; failedBatches: number; queuedBatches: number; lastError: { message: string } | null };
}>("status", {});

export function waveformChannels(batch: HistoryRecord) {
  const rate = batch.sampleRateHz;
  if (!batch.samples?.length || !batch.channels?.length || !rate || !Number.isFinite(rate) || rate <= 0 || batch.quality !== 0) return [];
  return batch.channels.flatMap((channel, index) => {
    if (!Number.isFinite(channel.scale) || !Number.isFinite(channel.offset)) return [];
    const values = batch.samples!.map(frame => {
      const value = Array.isArray(frame) ? frame[index] : index === 0 ? frame : null;
      return typeof value === "number" ? value * channel.scale + channel.offset : NaN;
    });
    return values.every(Number.isFinite) ? [{ ...channel, values }] : [];
  });
}
