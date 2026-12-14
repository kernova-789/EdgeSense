import type { IioOperationRequest } from "../telemetry/types";
import type {
  EdgeClient, HealthReady, HistoryPage, HistoryRecord, HistorySeries, HistoryWindow, RecordQuery,
} from "./types";
import { adaptOperation, adaptSnapshot, adaptTelemetry, isRecord } from "./adapters";

export { adaptRawBatch, adaptSnapshot, adaptSoundBatch, adaptTelemetry } from "./adapters";

export class HttpError extends Error {
  constructor(
    message: string,
    public readonly status: number,
    public readonly code?: string,
  ) {
    super(message);
    this.name = "HttpError";
  }
}

let operatorToken = "";

export function setOperatorToken(token: string) {
  operatorToken = token.trim();
}

export function getOperatorToken(): string {
  return operatorToken;
}

export function hasOperatorToken(): boolean {
  return operatorToken.length > 0;
}

export function canSubmitCredentialsOnOrigin(
  loc: Pick<Location, "protocol" | "hostname"> | undefined = typeof window !== "undefined"
    ? window.location
    : undefined,
): boolean {
  if (!loc) return true;
  if (loc.protocol === "https:") return true;
  return (
    loc.hostname === "localhost" ||
    loc.hostname === "127.0.0.1" ||
    loc.hostname === "::1" ||
    loc.hostname === "[::1]"
  );
}

export function buildIioOperationBody(payload: IioOperationRequest): Record<string, unknown> {
  // 后端严格限制字段数量，不能把表单上的其他属性传给设备。
  const { expectedRevision, expectedDeviceGeneration, clientRequestId } = payload;
  const target = { expectedRevision, expectedDeviceGeneration, clientRequestId };
  return "settings" in payload
    ? { ...target, settings: payload.settings }
    : { ...target, key: payload.key, value: payload.value };
}

function apiBase(): string {
  const configured = (import.meta.env.VITE_API_BASE_URL || "").replace(/\/$/, "");
  return `${configured}/api/v1`;
}

async function httpRequest<T>(
  path: string,
  options: {
    method?: "GET" | "POST";
    body?: unknown;
    signal?: AbortSignal;
    acceptStatuses?: number[];
    timeoutMs?: number;
  } = {},
): Promise<{ status: number; data: T }> {
  const { method = "GET", body, signal, acceptStatuses = [], timeoutMs = 12_000 } = options;
  const controller = new AbortController();
  const onAbort = () => controller.abort(signal?.reason);
  if (signal?.aborted) onAbort();
  else signal?.addEventListener("abort", onAbort, { once: true });
  const timer = setTimeout(
    () => controller.abort(new DOMException("请求超时", "TimeoutError")),
    timeoutMs,
  );

  try {
    const headers: Record<string, string> = {};
    if (body !== undefined) {
      headers["Content-Type"] = "application/json";
    }
    if (method === "POST" && operatorToken) {
      headers.Authorization = `Bearer ${operatorToken}`;
    }

    const response = await fetch(apiBase() + path, {
      method,
      credentials: "same-origin",
      headers,
      body: body === undefined ? undefined : JSON.stringify(body),
      signal: controller.signal,
    });

    const accepted = response.ok || acceptStatuses.includes(response.status);
    const payload = await response.json().catch(() => {
      if (!accepted) {
        throw new HttpError(`服务返回 ${response.status}`, response.status);
      }
      throw new Error("服务返回了无法解析的 JSON 数据。");
    });

    if (!accepted) {
      const msg = isRecord(payload) && typeof payload.message === "string"
        ? payload.message
        : `服务返回 ${response.status}`;
      const code = isRecord(payload) && typeof payload.code === "string"
        ? payload.code
        : undefined;
      throw new HttpError(msg, response.status, code);
    }

    return { status: response.status, data: payload as T };
  } catch (error) {
    if (
      controller.signal.reason &&
      typeof controller.signal.reason === "object" &&
      "name" in controller.signal.reason &&
      (controller.signal.reason as { name?: string }).name === "TimeoutError"
    ) {
      throw new DOMException(
        "请求超时。设备任务可能仍在后台执行，请刷新状态后确认结果。",
        "TimeoutError",
      );
    }
    throw error;
  } finally {
    clearTimeout(timer);
    signal?.removeEventListener("abort", onAbort);
  }
}

async function get<T>(path: string, signal?: AbortSignal, timeoutMs?: number): Promise<T> {
  const { data } = await httpRequest<T>(path, { signal, timeoutMs });
  return data;
}

async function post<T>(path: string, body: unknown, timeoutMs?: number, signal?: AbortSignal): Promise<T> {
  const { data } = await httpRequest<T>(path, { method: "POST", body, signal, timeoutMs });
  return data;
}

function historyParams({ startUs, endUs, sensorId }: HistoryWindow) {
  const params = new URLSearchParams({
    startUs: String(Math.floor(startUs)),
    endUs: String(Math.floor(endUs)),
  });
  if (sensorId) params.set("sensorId", sensorId);
  return params;
}

function historyRecords(query: RecordQuery, signal?: AbortSignal) {
  const params = historyParams(query);
  params.set("order", query.order ?? "desc");
  params.set("includePayload", String(query.includePayload !== false));
  params.set("limit", String(query.limit ?? 100));
  if (query.dataType) params.set("dataType", query.dataType);
  if (query.unit) params.set("unit", query.unit);
  if (query.batchId) params.set("batchId", query.batchId);
  if (query.cursor) params.set("cursor", query.cursor);
  return get<HistoryPage<HistoryRecord>>(`/history/records?${params}`, signal, 20_000);
}

// 仅查所选记录的起始微秒。每页展开一批，其他大波形不会占用这一批的样本预算。
async function historyBatch(row: HistoryRecord, signal?: AbortSignal) {
  const query: RecordQuery = {
    sensorId: row.sensorId, dataType: row.dataType, unit: row.unit, batchId: row.batchId,
    startUs: row.timestampUs, endUs: row.timestampUs + 1, order: "asc", limit: 1,
  };
  const seen = new Set<string>();
  do {
    const page = await historyRecords(query, signal);
    const batch = page.items.find((item) => item.id === row.id);
    if (batch) {
      if (batch.samplesOmitted) throw new Error("该批次点数过大，服务端已省略展开。");
      return batch;
    }
    if (!page.hasMore || !page.nextCursor || seen.has(page.nextCursor)) break;
    query.cursor = page.nextCursor;
    seen.add(query.cursor);
  } while (!signal?.aborted);
  signal?.throwIfAborted();
  throw new Error("未在历史库中找到对应波形批次。");
}

const sensorPath = (id: string) => `/sensors/${encodeURIComponent(id)}`;
const eventPath = (id: string) => `/history/events/${encodeURIComponent(id)}`;

export const httpClient: EdgeClient = {
  isMock: false,
  snapshot: (signal) => get("/snapshot", signal).then(adaptSnapshot),
  telemetry: (id, signal) => get(`${sensorPath(id)}/telemetry`, signal).then(adaptTelemetry),
  submitIioOperation: (id, payload, signal) =>
    post(`${sensorPath(id)}/iio/operations`, buildIioOperationBody(payload), 15_000, signal).then(adaptOperation),
  getIioOperation: (id, op, signal) =>
    get(`${sensorPath(id)}/iio/operations/${encodeURIComponent(op)}`, signal).then(adaptOperation),

  healthLive: (signal) => get("/health/live", signal),
  async healthReady(signal) {
    const { status, data } = await httpRequest<Omit<HealthReady, "httpStatus">>(
      "/health/ready", { signal, acceptStatuses: [503] },
    );
    return { ...data, httpStatus: status };
  },
  monitoringState: (signal) => get("/monitoring", signal),
  saveMachine: (machine) => post("/machines", machine).then(adaptSnapshot),
  saveBinding: (binding) => post("/monitoring/bindings", binding).then(adaptSnapshot),
  recordWork: (work) => post("/monitoring/work", work).then(adaptSnapshot),
  acknowledgeAlarm: (id, note) =>
    post(`/alarms/${encodeURIComponent(id)}/acknowledge`, { note }).then(adaptSnapshot),

  historyStatus: (signal) => get("/history/status", signal),
  async historySeries(sensorId, signal) {
    const items: HistorySeries[] = [];
    const params = new URLSearchParams({ limit: "500" });
    for (let i = 0; i < 20; i++) {
      const page = await get<HistoryPage<HistorySeries>>(`/history/series?${params}`, signal);
      items.push(...page.items);
      if (!page.hasMore || !page.nextCursor) break;
      params.set("cursor", page.nextCursor);
    }
    return sensorId ? items.filter((item) => item.sensorId === sensorId) : items;
  },
  historyPlot(query, expectedIntervalUs, buckets = 400, signal) {
    const params = historyParams(query);
    params.set("dataType", query.dataType);
    params.set("unit", query.unit);
    params.set("buckets", String(buckets));
    if (expectedIntervalUs > 0) params.set("expectedIntervalUs", String(Math.floor(expectedIntervalUs)));
    return get(`/history/plot?${params}`, signal, 20_000);
  },
  historyRecords,
  historyBatch,
  historyOverview: (query, signal) => get(`/history/overview?${historyParams(query)}`, signal, 20_000),
  historyEvents(query, signal) {
    const params = historyParams(query);
    params.set("lifecycle", query.lifecycle ?? "active");
    params.set("order", "desc");
    params.set("limit", String(query.limit ?? 100));
    if (query.cursor) params.set("cursor", query.cursor);
    return get(`/history/events?${params}`, signal);
  },
  createHistoryEvent: (payload) => post("/history/events", payload),
  reviseHistoryEvent: (id, payload) => post(`${eventPath(id)}/revise`, payload),
  confirmHistoryEvent: (id, payload) => post(`${eventPath(id)}/confirm`, payload),
  noteHistoryEvent: (id, payload) => post(`${eventPath(id)}/note`, payload),
  revokeHistoryEvent: (id, payload) => post(`${eventPath(id)}/revoke`, payload),
  historyEventEvidence: (id, limit = 100, signal) =>
    get(`${eventPath(id)}/evidence?limit=${limit}`, signal),
  maintainHistory: () => post("/history/maintain", {}, 30_000),
  exportHistorySlice: (payload) => post("/history/slices", payload, 30_000),
  createHistoryBackup: (name) => post("/history/backups", { name }, 60_000),
};
