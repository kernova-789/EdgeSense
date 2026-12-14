import type {
  CreateReplayEventPayload, EventQuery, EventUpdate, HistoryClient, HistoryRecord, HistorySeries, ReplayEvent,
} from "./types";
import { synthRawBatch, synthSoundBatch } from "./mockSignals";

let maintenanceRuns = 2;
const nowUs = Date.now() * 1000;
const events: ReplayEvent[] = [
  {
    id: "ev-demo-1",
    sensorId: "sensor-1",
    dataType: "velocity_x_rms",
    startUs: nowUs - 2_400_000_000,
    endUs: nowUs - 2_100_000_000,
    assessment: "warning",
    severity: "warning",
    eventType: "vibration.transient",
    description: "启动升速阶段短暂速度烈度升高，随后回落至 A/B 分区。",
    source: "edgesense.monitor",
    modelVersion: "GB/T 6075.3-2011 · 刚性支承",
    confidence: 0.94,
    revision: 1,
    previousRevision: 0,
    action: "created",
    revoked: false,
    confirmed: true,
    confirmedAtUs: nowUs - 1_900_000_000,
    confirmedBy: "operator",
    note: "核查确认为正常启机工况",
    operation: {
      requestId: "req-demo-1",
      timestampUs: nowUs - 2_100_000_000,
      actor: "monitor",
      reason: "规则触发",
    },
  },
];

function eventFields(payload: Omit<CreateReplayEventPayload, "id">) {
  const { sensorId, dataType = "", startUs, endUs, assessment, severity, eventType, description = "", source } = payload;
  if (endUs <= startUs) throw new Error("事件结束时间必须晚于开始时间");
  return { sensorId, dataType, startUs, endUs, assessment, severity, eventType, description, source };
}

function operation({ requestId, actor, reason }: Omit<EventUpdate, "expectedRevision">) {
  return { requestId, actor, reason, timestampUs: Date.now() * 1000 };
}

function findEvent(id: string) {
  const event = events.find((item) => item.id === id);
  if (!event) throw new Error("事件不存在");
  return event;
}

const unconfirmed = { confirmed: false, confirmedAtUs: null, confirmedBy: "" };

function updateEvent(id: string, payload: EventUpdate, action: string, patch: Partial<ReplayEvent>) {
  const event = findEvent(id);
  if (event.revision !== payload.expectedRevision) throw new Error("事件版本冲突，请刷新后重试");
  if (event.revoked && action !== "note") throw new Error("已撤销的事件只能追加备注");
  if (action === "revised" && (event.sensorId !== patch.sensorId || event.dataType !== patch.dataType)) {
    throw new Error("修订时不能更改传感器或数据类型");
  }
  Object.assign(event, patch, {
    previousRevision: event.revision,
    revision: event.revision + 1,
    action,
    operation: operation(payload),
  });
  return { duplicate: false, event: structuredClone(event) };
}

// 对整个查询窗口统计。重叠的风险区间只计一次。
function summarize(items: ReplayEvent[], query: EventQuery) {
  const active = items.filter((e) => !e.revoked);
  const confirmed = items.filter((e) => e.confirmed).length;
  const risks = active.filter((e) => e.assessment === "warning" || e.assessment === "abnormal");
  let activeRiskDurationUs = 0;
  let coveredUntil = query.startUs;
  for (const event of risks.sort((a, b) => a.startUs - b.startUs)) {
    const end = Math.min(event.endUs, query.endUs);
    activeRiskDurationUs += Math.max(0, end - Math.max(coveredUntil, event.startUs));
    coveredUntil = Math.max(coveredUntil, end);
  }
  return {
    total: items.length, active: active.length, revoked: items.length - active.length,
    confirmed, unconfirmed: items.length - confirmed, activeRiskCount: risks.length, activeRiskDurationUs,
  };
}

export const mockHistory: HistoryClient = {
  async historyStatus() {
    const nowUs = Date.now() * 1000;
    return {
      enabled: true,
      directory: "/data/edgesense/replay",
      exportDirectory: "/data/edgesense/exports",
      retentionSeconds: 30 * 86400,
      backupSupported: true,
      space: {
        databaseBytes: 184 * 1024 * 1024,
        walBytes: 6 * 1024 * 1024,
        reusableBytes: 12 * 1024 * 1024,
        freeBytes: 860 * 1024 * 1024 * 1024,
      },
      batchState: {
        initialized: true,
        acceptsCreatedAtFromUs: nowUs - 86_400_000_000,
        recordTimeFromUs: nowUs - 7_200_000_000,
        storedReceipts: 2480,
      },
      ledger: {
        enqueuedBatches: 2480,
        committedBatches: 2480,
        replayedBatches: 0,
        insertedRecords: 74_280,
        duplicateRecords: 0,
        busyRetries: 0,
        droppedBatches: 0,
        failedBatches: 0,
        queuedBatches: 0,
        queuedBytes: 0,
        maintenanceRuns,
        recordsDeleted: 0,
        eventsDeleted: 0,
        receiptsDeleted: 0,
        lastError: null,
      },
    };
  },

  async historySeries(sensorId) {
    const nowUs = Date.now() * 1000;
    const startUs = nowUs - 3_600_000_000;
    const all: HistorySeries[] = [
      { sensorId: "sensor-1", dataType: "temp", unit: "°C", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "velocity_x_rms", unit: "mm/s", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "accel_x_rms", unit: "m/s²", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "count0_sound_rms_db", unit: "dB", startUs, endUs: nowUs, records: 1800, blocks: 0, encoding: "scalar" },
      { sensorId: "sensor-1", dataType: "vibration_iio_block", unit: "m/s²", startUs, endUs: nowUs, records: 120, blocks: 120, encoding: "i16_interleaved" },
      { sensorId: "sensor-1", dataType: "raw_sound_iio", unit: "count", startUs, endUs: nowUs, records: 40, blocks: 40, encoding: "i32_mono" },
    ];
    return sensorId ? all.filter((s) => s.sensorId === sensorId) : all;
  },

  async historyPlot(query, _expectedIntervalUs, buckets = 160) {
    const count = Math.min(buckets, 180);
    const step = (query.endUs - query.startUs) / count;
    const isTemp = query.dataType === "temp";
    const isSound = query.dataType.includes("sound");
    const base = isTemp ? 34.5 : isSound ? 62 : 2.1;
    const amp = isTemp ? 0.9 : isSound ? 2.4 : 0.35;

    const bucketItems = Array.from({ length: count }, (_, i) => {
      const startUs = Math.round(query.startUs + i * step);
      const endUs = Math.round(startUs + step);
      const mid = Math.round((startUs + endUs) / 2);
      const v = base + Math.sin(i / 9) * amp;
      return {
        startUs,
        endUs,
        minimum: { timestampUs: startUs, value: Number((v - amp * 0.25).toFixed(3)) },
        maximum: { timestampUs: mid, value: Number((v + amp * 0.25).toFixed(3)) },
        hasInvalidSamples: false,
      };
    });

    return {
      recordsScanned: count * 2,
      samplesVisited: count * 4,
      estimatedSampleTimes: false,
      gaps: [],
      channels: [
        {
          channel: query.dataType === "vibration_iio_block" ? "x" : "value",
          unit: query.unit,
          buckets: bucketItems,
        },
      ],
    };
  },

  async historyRecords(query) {
    const isBlock =
      query.dataType === "vibration_iio_block" ||
      query.dataType === "raw_sound_iio" ||
      query.dataType === "vibration_waveform" ||
      query.dataType === "sound_waveform";
    const span = query.endUs - query.startUs;
    const count = Math.min(query.limit ?? 20, 12, span);
    const items: HistoryRecord[] = Array.from({ length: count }, (_, i) => {
      const index = query.order === "asc" ? i : count - 1 - i;
      const ts = query.startUs + Math.floor(span * index / count);
      if (isBlock) {
        const isSound = query.dataType?.includes("sound");
        return {
          id: `rec-block-${i + 1}`,
          sensorId: query.sensorId || "sensor-1",
          dataType: query.dataType || "vibration_iio_block",
          unit: isSound ? "count" : "m/s²",
          timestampUs: ts,
          durationUs: isSound ? 256_000 : 192_000,
          quality: 0,
          kind: "block",
          sampleRateHz: isSound ? 16000 : 5333.4,
          encoding: isSound ? "i32_mono" : "i16_interleaved",
          source: "collector",
          batchId: `batch-${i + 1}`,
          blockBytes: isSound ? 16384 : 6144,
          sampleCount: isSound ? 4096 : 1024,
          channelCount: isSound ? 1 : 3,
        };
      }
      return {
        id: `rec-scalar-${i + 1}`,
        sensorId: query.sensorId || "sensor-1",
        dataType: query.dataType || "temp",
        unit: query.unit || "°C",
        timestampUs: ts,
        durationUs: 0,
        quality: 0,
        kind: "scalar",
        sampleRateHz: null,
        encoding: null,
        source: "collector",
        batchId: `batch-f-${i + 1}`,
        blockBytes: 0,
        value: Number((34.5 + Math.sin(i / 2) * 0.4).toFixed(2)),
      };
    });
    return { hasMore: false, nextCursor: null, items };
  },

  async historyBatch(row) {
    const isSound = row.dataType.includes("sound");
    if (isSound) {
      const batch = synthSoundBatch(99, "cfg-a19f02", "gen-0001", "automatic");
      return {
        ...row,
        sampleRateHz: 16000,
        sampleCount: 4096,
        channelCount: 1,
        channels: [{ name: "sound", scale: 1, offset: 0, unit: "count" }],
        samples: batch.samples,
      };
    }
    const raw = synthRawBatch(99, 5333.4, 1024, "automatic");
    const scale = 0.001;
    return {
      ...row,
      sampleRateHz: 5333.4,
      sampleCount: 1024,
      channelCount: 3,
      channels: [
        { name: "x", scale, offset: 0, unit: "m/s²" },
        { name: "y", scale, offset: 0, unit: "m/s²" },
        { name: "z", scale, offset: 0, unit: "m/s²" },
      ],
      samples: raw.axes.x.map((_, i) => [
        Math.round(raw.axes.x[i]! / scale),
        Math.round(raw.axes.y[i]! / scale),
        Math.round(raw.axes.z[i]! / scale),
      ]),
    };
  },

  async historyOverview(query) {
    const seriesList = await mockHistory.historySeries(query.sensorId);
    return {
      startUs: query.startUs,
      endUs: query.endUs,
      coverage: 0.992,
      anomalyCount: 1,
      anomalyDurationUs: 300_000_000,
      series: seriesList.map((s) => ({
        sensorId: s.sensorId,
        dataType: s.dataType,
        unit: s.unit,
        coverage: 0.992,
        anomalyCount: s.dataType === "velocity_x_rms" ? 1 : 0,
        anomalyDurationUs: s.dataType === "velocity_x_rms" ? 300_000_000 : 0,
        trend: [],
      })),
    };
  },

  async historyEvents(query) {
    const { sensorId, startUs, endUs, lifecycle = "active", limit = 100 } = query;
    const items = events.filter((event) =>
      (!sensorId || event.sensorId === sensorId) && event.endUs > startUs && event.startUs < endUs &&
      (lifecycle === "all" || event.revoked === (lifecycle === "revoked"))
    ).sort((a, b) => b.startUs - a.startUs);
    const offset = Number(query.cursor ?? 0);
    const hasMore = offset + limit < items.length;
    return {
      hasMore,
      nextCursor: hasMore ? String(offset + limit) : null,
      summary: summarize(items, query),
      items: structuredClone(items.slice(offset, offset + limit)),
    };
  },

  async createHistoryEvent(payload) {
    if (events.some((e) => e.id === payload.id)) throw new Error("事件已存在");
    const event: ReplayEvent = {
      id: payload.id,
      ...eventFields(payload),
      ...unconfirmed,
      modelVersion: "", confidence: null, revision: 1, previousRevision: 0,
      action: "created", revoked: false, note: "", operation: operation(payload),
    };
    events.unshift(event);
    return { duplicate: false, event: structuredClone(event) };
  },

  async reviseHistoryEvent(id, payload) {
    return updateEvent(id, payload, "revised", { ...eventFields(payload), ...unconfirmed });
  },

  async confirmHistoryEvent(id, payload) {
    const status = payload.confirmed
      ? { confirmed: true, confirmedBy: payload.actor, confirmedAtUs: Date.now() * 1000 }
      : unconfirmed;
    return updateEvent(id, payload, "confirmation", { ...status, note: payload.note ?? "" });
  },

  async noteHistoryEvent(id, payload) {
    if (!payload.note) throw new Error("备注不能为空");
    return updateEvent(id, payload, "note", { note: payload.note });
  },

  async revokeHistoryEvent(id, payload) {
    return updateEvent(id, payload, "revoked", { revoked: true });
  },

  async historyEventEvidence(id, limit = 50) {
    const { sensorId, dataType, startUs, endUs, revoked } = findEvent(id);
    if (revoked) throw new Error("已撤销的事件无法查询当前证据");
    return mockHistory.historyRecords({ sensorId, dataType, startUs, endUs, limit });
  },

  async maintainHistory() {
    maintenanceRuns += 1;
    return {
      recordsDeleted: 0,
      eventsDeleted: 0,
      receiptsDeleted: 12,
      checkpointBusy: false,
      cleanupComplete: true,
      cleanupMessage: "WAL 检查点与过期回执清理完成",
    };
  },

  async exportHistorySlice(payload) {
    return {
      outputFile: `/data/edgesense/exports/${payload.fileName}`,
      sliceDatabaseId: `slice-${Date.now()}`,
      recordsExported: 420,
      eventsExported: payload.includeEvents ? 1 : 0,
      fileBytes: 512 * 1024,
    };
  },

  async createHistoryBackup(name) {
    return {
      directory: `/data/edgesense/exports/${name}`,
      backupId: `bkp-${Date.now()}`,
      sha256: "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
      bytes: 184 * 1024 * 1024,
      records: 74_280,
      effectiveEvents: events.filter((e) => !e.revoked).length,
      verified: true,
      elapsedMs: 412,
    };
  },
};
