import { effectScope } from "vue";
import { describe, expect, it, vi } from "vitest";
import { mockHistory } from "../../src/api/mockHistory";
import { nextQuery, type CreateReplayEventPayload } from "../../src/api/types";
import { parseShanghaiDateTimeInputUs, toShanghaiDateTimeInput } from "../../src/utils/format";
import { useLatestRequest } from "../../src/api/useLatestRequest";

describe("历史查询", () => {
  it("未编辑的回放区间保留原始微秒，改动后的时间使用表单值", () => {
    const start = 1700000000123456;
    const input = toShanghaiDateTimeInput(Math.floor(start / 1000));
    expect(parseShanghaiDateTimeInputUs(input, start)).toBe(start);
    expect(parseShanghaiDateTimeInputUs(input, start + 1)).toBe(start + 1);
    expect(parseShanghaiDateTimeInputUs(input, start - 1_000_000)).toBe(1700000000000000);
  });

  it("短区间模拟记录不会超出起止范围", async () => {
    const query = { startUs: 100, endUs: 102 };
    const page = await mockHistory.historyRecords(query);
    expect(page.items.map(r => r.timestampUs)).toEqual([101, 100]);
  });

  it("新查询取代旧查询，忽略过期结果和组件卸载后的错误", async () => {
    const scope = effectScope();
    const request = scope.run(useLatestRequest)!;
    const apply = vi.fn();
    const fail = vi.fn();
    const first = request.run(async () => "旧结果", apply, fail);
    const latest = request.run(async () => "新结果", apply, fail);
    await Promise.all([first, latest]);
    expect(apply.mock.calls).toEqual([["新结果"]]);
    expect(request.loading.value).toBe(false);
    const load = vi.fn(async (_signal: AbortSignal) => { throw new Error("迟到的错误"); });
    const pending = request.run(load, apply, fail);
    scope.stop();
    expect(load.mock.calls[0]![0].aborted).toBe(true);
    await pending;
    expect(fail).not.toHaveBeenCalled();
  });

  it("分页保留首屏条件，结束时清除游标", () => {
    const form = { startUs: 10, endUs: 40, sensorId: "a", includePayload: false };
    const query = nextQuery(form, { hasMore: true, nextCursor: "page2", items: [] });
    form.endUs = 50;
    expect(query).toEqual({ ...form, endUs: 40, cursor: "page2" });
    expect(nextQuery(query!, { hasMore: false, nextCursor: null, items: [] })).toBeNull();
  });
});

describe("模拟 Replay 事件", () => {
  function payload(id: string, sensorId: string, startUs = 10, endUs = 40): CreateReplayEventPayload {
    return {
      id, sensorId, startUs, endUs, dataType: "temp", assessment: "warning", severity: "warning",
      eventType: "manual", source: "test", requestId: id, actor: "owner", reason: "登记",
    };
  }

  const update = (expectedRevision: number) => ({
    expectedRevision, requestId: "edit-" + expectedRevision, actor: "reviewer", reason: "复核",
  });

  it("修订不能更换测点，修改评估后需重新确认，撤销后只允许备注", async () => {
    const data = payload("ev-revise", "sensor-1");
    const { id } = data;
    const created = await mockHistory.createHistoryEvent(data);
    await expect(mockHistory.createHistoryEvent({ ...data, requestId: "duplicate" })).rejects.toThrow("已存在");
    const { event } = await mockHistory.confirmHistoryEvent(id, { ...update(1), confirmed: true });
    expect(event).toMatchObject({ revision: 2, confirmed: true, confirmedBy: "reviewer" });
    expect(created.event.confirmed).toBe(false);
    await expect(mockHistory.reviseHistoryEvent(id, { ...data, ...update(2), sensorId: "other" }))
      .rejects.toThrow("不能更改");
    const revised = await mockHistory.reviseHistoryEvent(id, { ...data, ...update(2), assessment: "normal" });
    expect(revised.event).toMatchObject({
      revision: 3, previousRevision: 2, confirmed: false, confirmedAtUs: null, confirmedBy: "",
      operation: { requestId: "edit-2", actor: "reviewer" },
    });
    await expect(mockHistory.revokeHistoryEvent(id, update(2))).rejects.toThrow("版本冲突");
    await expect(mockHistory.noteHistoryEvent(id, { ...update(2), note: "旧版" })).rejects.toThrow("版本冲突");
    await mockHistory.revokeHistoryEvent(id, update(3));
    await expect(mockHistory.confirmHistoryEvent(id, { ...update(4), confirmed: true })).rejects.toThrow("已撤销");
    const note = await mockHistory.noteHistoryEvent(id, { ...update(4), note: "已复核" });
    expect(note.event).toMatchObject({ previousRevision: 4, revision: 5, revoked: true, note: "已复核" });
    const window = { sensorId: data.sensorId, startUs: 0, endUs: 50 };
    expect((await mockHistory.historyEvents(window)).items).toHaveLength(0);
    expect((await mockHistory.historyEvents({ ...window, lifecycle: "revoked" })).summary.revoked).toBe(1);
  });

  it("统计使用完整的筛选结果，风险区间取窗口内并集，不重复计算", async () => {
    const sensorId = "sensor-2";
    await mockHistory.createHistoryEvent(payload("ev-a", sensorId, 5, 30));
    await mockHistory.createHistoryEvent(payload("ev-b", sensorId, 20, 60));
    await mockHistory.createHistoryEvent({ ...payload("ev-c", sensorId, 14, 20), assessment: "normal" });
    await mockHistory.createHistoryEvent(payload("ev-d", sensorId, 50, 80));
    const query = { startUs: 10, endUs: 50, sensorId, limit: 2 };
    const page = await mockHistory.historyEvents(query);
    expect(page.summary).toMatchObject({ total: 3, activeRiskCount: 2, activeRiskDurationUs: 40 });
    expect(page.items.map(e => e.id)).toEqual(["ev-b", "ev-c"]);
    const last = await mockHistory.historyEvents(nextQuery(query, page)!);
    expect(last.items.map(e => e.id)).toEqual(["ev-a"]);
    expect(last.hasMore).toBe(false);
    expect(last.summary).toEqual(page.summary);
  });
});
