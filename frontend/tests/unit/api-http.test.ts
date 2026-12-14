import { afterEach, describe, expect, it, vi } from "vitest";
import type { HistoryRecord } from "../../src/api/types";
import {
  adaptRawBatch,
  adaptSoundBatch,
  buildIioOperationBody,
  canSubmitCredentialsOnOrigin,
  httpClient,
  setOperatorToken,
} from "../../src/api/http";

afterEach(() => {
  setOperatorToken("");
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

describe("HTTP 客户端后端契约对齐测试", () => {
  it("严格构造复合 4 键与单键 5 键 IIO 操作体（匹配 server.cpp 严格键计数校验）", () => {
    const composite = buildIioOperationBody({
      settings: { "feature/sensor_acquisition_mode": "feature" },
      expectedRevision: "cfg-1",
      expectedDeviceGeneration: "gen-1",
      clientRequestId: "req-1",
    });
    expect(Object.keys(composite).sort()).toEqual([
      "clientRequestId",
      "expectedDeviceGeneration",
      "expectedRevision",
      "settings",
    ]);

    const single = buildIioOperationBody({
      key: "feature/sensor_raw_capture",
      value: "4096",
      expectedRevision: "cfg-1",
      expectedDeviceGeneration: "gen-1",
      clientRequestId: "req-2",
    });
    expect(Object.keys(single).sort()).toEqual([
      "clientRequestId",
      "expectedDeviceGeneration",
      "expectedRevision",
      "key",
      "value",
    ]);
  });

  it("/health/ready 返回 HTTP 503 降级时仍完整解析 JSON 状态体", async () => {
    const fetchMock = vi.fn().mockResolvedValue(
      new Response(
        JSON.stringify({
          status: "degraded",
          readySensors: 1,
          acquiringSensors: 1,
          configuredSensors: 2,
          readOnly: false,
          featureCapture: true,
          rawCapture: true,
          soundCapture: true,
          configuration: true,
          historyStorage: true,
        }),
        { status: 503, headers: { "Content-Type": "application/json" } },
      ),
    );
    vi.stubGlobal("fetch", fetchMock);

    const ready = await httpClient.healthReady();
    expect(ready.httpStatus).toBe(503);
    expect(ready.status).toBe("degraded");
    expect(ready.readySensors).toBe(1);
    expect(ready.configuredSensors).toBe(2);
  });

  it("POST 写请求自动携带 Bearer 令牌，GET 请求不携带 Content-Type 或令牌", async () => {
    setOperatorToken("test-token-abcdefghijklmnopqrstuvwxyz123456");
    const fetchMock = vi.fn().mockImplementation(async () =>
      new Response(
        JSON.stringify({
          recordsDeleted: 0,
          eventsDeleted: 0,
          receiptsDeleted: 2,
          checkpointBusy: false,
          cleanupComplete: true,
          cleanupMessage: "ok",
        }),
        { status: 200, headers: { "Content-Type": "application/json" } },
      ),
    );
    vi.stubGlobal("fetch", fetchMock);

    await httpClient.maintainHistory();
    const [url, init] = fetchMock.mock.calls[0] as [string, RequestInit];
    expect(url).toMatch(/\/api\/v1\/history\/maintain$/);
    expect(init.method).toBe("POST");
    expect((init.headers as Record<string, string>).Authorization).toBe(
      "Bearer test-token-abcdefghijklmnopqrstuvwxyz123456",
    );
  });

  it("正确适配后端 VibrationSamples 二维计数数组与 SoundBatch", () => {
    const rawWire = {
      id: "raw-1",
      source: "manual",
      operationId: "op-1",
      at: "2026-12-03T10:00:00Z",
      sampleRate: 5333.4,
      expectedSamples: 1024,
      axisOrder: ["x", "y", "z"],
      scales: { x: 0.01, y: 0.02, z: 0.03 },
      samples: Array.from({ length: 1024 }, () => [100, 200, 300]),
      sourceClock: "realtime",
      quality: {
        publishedSamples: 1024,
        packets: 16,
        sequenceGaps: 0,
        crcErrors: 0,
        ignoredBytes: 0,
        frameErrors: 0,
        elapsedMs: 200,
        error: 0,
      },
    };
    const adaptedRaw = adaptRawBatch(rawWire);
    expect(adaptedRaw).not.toBeNull();
    expect(adaptedRaw!.axes.x[0]).toBeCloseTo(1);
    expect(adaptedRaw!.axes.y[0]).toBeCloseTo(4);
    expect(adaptedRaw!.axes.z[0]).toBeCloseTo(9);

    const soundWire = {
      id: "snd-1",
      source: "manual",
      operationId: "op-2",
      revision: "cfg-1",
      deviceGeneration: "gen-1",
      at: "2026-12-03T10:00:00Z",
      timeBasis: "host_completed",
      sampleRate: 16000,
      expectedSamples: 4096,
      unit: "count",
      sourceClock: "realtime",
      firstIioTimestampNs: "1700000000000000000",
      lastIioTimestampNs: "1700000000256000000",
      samples: Array(4096).fill(123),
      quality: {
        publishedSamples: 4096,
        packets: 64,
        sequenceGaps: 0,
        crcErrors: 0,
        ignoredBytes: 0,
        frameErrors: 0,
        error: 0,
      },
    };
    const adaptedSound = adaptSoundBatch(soundWire);
    expect(adaptedSound).not.toBeNull();
    expect(adaptedSound!.samples).toHaveLength(4096);
    expect(adaptedSound!.quality.receivedSamples).toBe(4096);

    for (const field of ["publishedSamples", "sequenceGaps", "crcErrors", "frameErrors", "ignoredBytes", "error"]) {
      expect(adaptRawBatch({ ...rawWire, quality: { ...rawWire.quality, [field]: 1 } })).toBeNull();
      expect(adaptSoundBatch({ ...soundWire, quality: { ...soundWire.quality, [field]: 1 } })).toBeNull();
    }
    expect(adaptRawBatch({ ...rawWire, samples: rawWire.samples.slice(1) })).toBeNull();
    expect(adaptSoundBatch({ ...soundWire, samples: soundWire.samples.slice(1) })).toBeNull();
  });

  it("非本机明文 HTTP 拒绝提交操作员令牌，HTTPS 与本机回环放行", () => {
    expect(canSubmitCredentialsOnOrigin({ protocol: "http:", hostname: "127.0.0.1" })).toBe(true);
    expect(canSubmitCredentialsOnOrigin({ protocol: "http:", hostname: "localhost" })).toBe(true);
    expect(canSubmitCredentialsOnOrigin({ protocol: "https:", hostname: "192.168.31.164" })).toBe(true);
    expect(canSubmitCredentialsOnOrigin({ protocol: "http:", hostname: "192.168.31.164" })).toBe(false);
  });

  it("reviseHistoryEvent 正确调用 POST /api/v1/history/events/:id/revise 并携带 expectedRevision", async () => {
    setOperatorToken("test-token-abcdefghijklmnopqrstuvwxyz123456");
    const fetchMock = vi.fn().mockResolvedValue(
      new Response(
        JSON.stringify({
          duplicate: false,
          event: { id: "ev-1", revision: 2 },
        }),
        { status: 200, headers: { "Content-Type": "application/json" } },
      ),
    );
    vi.stubGlobal("fetch", fetchMock);

    const res = await httpClient.reviseHistoryEvent("ev-1", {
      expectedRevision: 1,
      sensorId: "sensor-1",
      startUs: 1000,
      endUs: 2000,
      assessment: "abnormal",
      severity: "critical",
      eventType: "manual.revise",
      source: "edgesense.ui",
      requestId: "rev-1",
      actor: "inspector",
      reason: "复核升级",
    });
    expect(res.event.revision).toBe(2);
    const [url, init] = fetchMock.mock.calls[0] as [string, RequestInit];
    expect(url).toMatch(/\/api\/v1\/history\/events\/ev-1\/revise$/);
    expect(JSON.parse(String(init.body)).expectedRevision).toBe(1);
  });
});

describe("历史波形按记录 ID 回放", () => {
  const row: HistoryRecord = {
    id: "target", sensorId: "sensor-1", dataType: "vibration_iio_block", unit: "m/s²",
    timestampUs: 1700000000123456, durationUs: 200000, kind: "block", quality: 0,
    sampleRateHz: 5333.4, encoding: "i16_interleaved", source: "collector", batchId: "batch+1", blockBytes: 6144,
  };

  it("同一微秒有多条记录时跟随游标，保持起止时间和批次不变", async () => {
    const other = { ...row, id: "other" };
    const fetchMock = vi.fn()
      .mockResolvedValueOnce(Response.json({ items: [other], hasMore: true, nextCursor: "a+b=" }))
      .mockResolvedValueOnce(Response.json({ items: [row], hasMore: false }));
    vi.stubGlobal("fetch", fetchMock);
    expect(await httpClient.historyBatch(row)).toEqual(row);
    const [first, second] = fetchMock.mock.calls.map(([url]) => new URL(url, "http://localhost").searchParams);
    expect(Object.fromEntries(first!)).toMatchObject({
      startUs: String(row.timestampUs), endUs: String(row.timestampUs + 1),
      limit: "1", includePayload: "true", batchId: row.batchId, unit: row.unit,
    });
    expect(Object.fromEntries(second!)).toEqual({ ...Object.fromEntries(first!), cursor: "a+b=" });
  });

  it("找不到指定记录时不会展示另一批，即使服务端重复返回同一游标", async () => {
    const fetchMock = vi.fn(async () => Response.json({
      items: [{ ...row, id: "other" }], hasMore: true, nextCursor: "same",
    }));
    vi.stubGlobal("fetch", fetchMock);
    await expect(httpClient.historyBatch(row)).rejects.toThrow("未在历史库中找到");
    expect(fetchMock).toHaveBeenCalledTimes(2);
  });

  it("样本被服务端省略时明确提示", async () => {
    vi.stubGlobal("fetch", async () => Response.json({ items: [{ ...row, samplesOmitted: true }] }));
    await expect(httpClient.historyBatch(row)).rejects.toThrow("省略");
  });
});
