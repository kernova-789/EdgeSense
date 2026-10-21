import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { httpApi, HttpError } from "../../src/api/http";
import {
  validateSupportTicket,
  type SupportSubmission,
  type SupportTicket,
  type RemoteSession,
} from "../../src/support/types";

const submission: SupportSubmission = {
  clientRequestId: "client-1",
  deviceId: "board-A",
  assistance: "remote_console",
  category: "connection",
  contact: { name: "测试用户", channel: "phone", value: "123456789" },
  description: "传感器连接不上",
  sensorId: "sensor-2",
};
const ticket: SupportTicket = {
  id: "SUPPORT/1",
  clientRequestId: "client-1",
  deviceId: "board-A",
  assistance: "remote_console",
  source: "device",
  state: "received",
  notification: "queued",
  remote: null,
  createdAt: "2026-10-21T10:00:00Z",
  updatedAt: "2026-10-21T10:00:00Z",
};
const remote: RemoteSession = {
  id: "session/1",
  deviceId: "board-A",
  requestId: ticket.id,
  state: "awaiting_confirmation",
  technician: { id: "tech-1", name: "技术支持" },
  scope: "web_console",
  permissions: ["read_status", "configure_sensors"],
  expiresAt: "2026-10-21T10:15:00Z",
};
let storage: Map<string, string>;
beforeEach(() => {
  storage = new Map();
  vi.stubGlobal("localStorage", {
    getItem: (k: string) => storage.get(k) || null,
    setItem: (k: string, v: string) => storage.set(k, v),
  });
});
afterEach(() => {
  vi.unstubAllGlobals();
  vi.useRealTimers();
  vi.resetModules();
});

describe("终端身份与协助路由", () => {
  it("只接受设备服务提供的真实身份，不接受演示身份或缺失序列号", async () => {
    const identity = {
      id: "board-A",
      serialNumber: "ES-0001",
      name: "边缘终端",
      source: "device",
      remoteSupportConfigured: true,
    };
    const fetch = vi
      .fn()
      .mockResolvedValue({ ok: true, json: async () => identity });
    vi.stubGlobal("fetch", fetch);
    expect(await httpApi.deviceIdentity()).toEqual(identity);
    expect(fetch.mock.calls[0]![0]).toBe("/api/v1/device/identity");
    for (const value of [
      { ...identity, source: "mock" },
      { ...identity, serialNumber: "" },
    ]) {
      fetch.mockResolvedValueOnce({ ok: true, json: async () => value });
      await expect(httpApi.deviceIdentity()).rejects.toThrow("终端的身份");
    }
  });
  it("提交带终端编号，查询工单及设备当前申请时核对终端绑定", async () => {
    const fetch = vi
      .fn()
      .mockResolvedValue({ ok: true, json: async () => ticket });
    vi.stubGlobal("fetch", fetch);
    expect(await httpApi.submitSupport(submission)).toEqual(ticket);
    await httpApi.supportTicket(ticket.id, "board-A");
    await httpApi.currentSupport("board-A");
    expect(fetch.mock.calls[0]![0]).toBe("/api/v1/support/requests");
    expect(JSON.parse(fetch.mock.calls[0]![1].body)).toEqual(submission);
    expect(fetch.mock.calls[1]![0]).toBe(
      "/api/v1/support/requests/SUPPORT%2F1",
    );
    expect(fetch.mock.calls[2]![0]).toBe("/api/v1/support/requests/current");
    await expect(httpApi.currentSupport("board-B")).rejects.toThrow(
      "终端或请求状态不匹配",
    );
    fetch.mockResolvedValueOnce({ ok: true, json: async () => null });
    expect(await httpApi.currentSupport("board-A")).toBeNull();
  });
  it("拒绝串到其他终端、其他会话、不支持的权限或非网页范围", async () => {
    for (const session of [
      { ...remote, deviceId: "board-B" },
      { ...remote, requestId: "other" },
      { ...remote, scope: "desktop" },
      { ...remote, permissions: ["shell"] },
    ]) {
      expect(() =>
        validateSupportTicket(
          { ...ticket, remote: session } as SupportTicket,
          "device",
          "board-A",
        ),
      ).toThrow();
    }
    expect(() =>
      validateSupportTicket(
        { ...ticket, state: "closed", remote },
        "device",
        "board-A",
      ),
    ).toThrow("活动远程会话");
    const fetch = vi.fn();
    vi.stubGlobal("fetch", fetch);
    for (const value of [
      { ...ticket, deviceId: "board-B" },
      { ...ticket, source: "mock" },
      { ...ticket, clientRequestId: "other" },
    ]) {
      fetch.mockResolvedValueOnce({ ok: true, json: async () => value });
      await expect(httpApi.submitSupport(submission)).rejects.toThrow();
    }
  });
  it("按申请及会话 ID 提交决定；结束后必须收到设备的结束确认", async () => {
    const fetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({
        ...ticket,
        remote: { ...remote, state: "connecting" },
      }),
    });
    vi.stubGlobal("fetch", fetch);
    await httpApi.decideRemote(ticket.id, "board-A", remote.id, "allow");
    expect(fetch.mock.calls[0]![0]).toBe(
      "/api/v1/support/requests/SUPPORT%2F1/remote-sessions/session%2F1/decision",
    );
    expect(JSON.parse(fetch.mock.calls[0]![1].body)).toEqual({
      deviceId: "board-A",
      decision: "allow",
    });
    await expect(httpApi.stopSupport(ticket.id, "board-A")).rejects.toThrow(
      "尚未确认结束",
    );
    fetch.mockResolvedValueOnce({
      ok: true,
      json: async () => ({
        ...ticket,
        state: "closed",
        remote: { ...remote, state: "ended" },
      }),
    });
    expect((await httpApi.stopSupport(ticket.id, "board-A")).state).toBe(
      "closed",
    );
    expect(fetch.mock.calls[2]![0]).toBe(
      "/api/v1/support/requests/SUPPORT%2F1/stop",
    );
  });
  it("未实现接口保留 HTTP 错误，不回退演示", async () => {
    vi.stubGlobal(
      "fetch",
      vi.fn().mockResolvedValue({
        ok: false,
        status: 404,
        json: async () => {
          throw new SyntaxError();
        },
      }),
    );
    const result = httpApi.submitSupport(submission);
    await expect(result).rejects.toBeInstanceOf(HttpError);
    await expect(result).rejects.toHaveProperty("status", 404);
  });
  it("提交超时结果未知；状态查询可取消", async () => {
    vi.useFakeTimers();
    vi.stubGlobal(
      "fetch",
      vi.fn(
        (_url, init: RequestInit) =>
          new Promise((_resolve, reject) =>
            init.signal!.addEventListener("abort", () =>
              reject(init.signal!.reason),
            ),
          ),
      ),
    );
    const assertion = expect(
      httpApi.submitSupport(submission),
    ).rejects.toHaveProperty("name", "TimeoutError");
    await vi.advanceTimersByTimeAsync(10000);
    await assertion;
    const controller = new AbortController();
    const pending = httpApi.supportTicket(
      ticket.id,
      "board-A",
      controller.signal,
    );
    controller.abort();
    await expect(pending).rejects.toHaveProperty("name", "AbortError");
  });
  it("模拟申请绑定终端，幂等重试且记录不保存联系方式", async () => {
    const mock = await import("../../src/support/mock");
    const input = { ...submission, deviceId: mock.mockDeviceIdentity.id };
    const first = await mock.submitMockSupport(input);
    expect(await mock.submitMockSupport(input)).toEqual(first);
    expect(first).toMatchObject({
      source: "mock",
      remote: null,
      notification: "queued",
      deviceId: mock.mockDeviceIdentity.id,
    });
    expect((await mock.currentMockSupport(input.deviceId))?.id).toBe(first.id);
    expect([...storage.values()].join("")).not.toContain(input.contact.value);
    await expect(
      mock.submitMockSupport({ ...input, description: "修改了内容" }),
    ).rejects.toThrow("内容不能改变");
    await expect(mock.readMockSupport(first.id, "board-B")).rejects.toThrow(
      "不属于",
    );
  });
  it("申请本身不连接，技术人员发起且用户允许才模拟连接；过期不能再次授权", async () => {
    vi.useFakeTimers();
    vi.setSystemTime(new Date("2026-10-21T10:00:00Z"));
    const mock = await import("../../src/support/mock");
    const t = await mock.submitMockSupport({
      ...submission,
      deviceId: mock.mockDeviceIdentity.id,
    });
    const offered = await mock.offerMockRemote(t.id, t.deviceId);
    expect(offered.remote?.state).toBe("awaiting_confirmation");
    await expect(
      mock.decideMockRemote(t.id, t.deviceId, "wrong", "allow"),
    ).rejects.toThrow("会话不匹配");
    expect(
      (
        await mock.decideMockRemote(
          t.id,
          t.deviceId,
          offered.remote!.id,
          "allow",
        )
      ).remote?.state,
    ).toBe("connected");
    vi.setSystemTime(new Date("2026-10-21T10:16:00Z"));
    expect((await mock.readMockSupport(t.id, t.deviceId)).remote?.state).toBe(
      "expired",
    );
    await expect(
      mock.decideMockRemote(t.id, t.deviceId, offered.remote!.id, "allow"),
    ).rejects.toThrow("过期");
    const repeatedOffer = await mock.offerMockRemote(t.id, t.deviceId);
    const declined = await mock.decideMockRemote(
      t.id,
      t.deviceId,
      repeatedOffer.remote!.id,
      "decline",
    );
    expect(
      await mock.decideMockRemote(
        t.id,
        t.deviceId,
        repeatedOffer.remote!.id,
        "decline",
      ),
    ).toEqual(declined);
    const ended = await mock.stopMockSupport(t.id, t.deviceId);
    expect(ended.state).toBe("closed");
    expect((await mock.currentMockSupport(t.deviceId))?.state).toBe("closed");
  });
});
