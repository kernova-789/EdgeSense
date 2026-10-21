import { afterEach, describe, expect, it, vi } from "vitest";
import { httpApi } from "../../src/api/http";

afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

describe("HTTP 状态轮询的前后台切换", () => {
  it("后台终止读取、停止轮询，回到前台立即读一次且不并发；卸载清理监听", async () => {
    vi.useFakeTimers();
    const document = Object.assign(new EventTarget(), { hidden: false });
    vi.stubGlobal("document", document);
    const fetchMock = vi.fn(
      (_url: string, init: RequestInit) =>
        new Promise((_resolve, reject) => {
          init.signal!.addEventListener(
            "abort",
            () => reject(init.signal!.reason),
            { once: true },
          );
        }),
    );
    vi.stubGlobal("fetch", fetchMock);
    const onData = vi.fn(),
      onError = vi.fn();
    const stop = httpApi.subscribe(onData, onError);
    await vi.advanceTimersByTimeAsync(3000);
    expect(fetchMock).toHaveBeenCalledTimes(1);
    document.hidden = true;
    document.dispatchEvent(new Event("visibilitychange"));
    expect(fetchMock.mock.calls[0]![1].signal?.aborted).toBe(true);
    await vi.advanceTimersByTimeAsync(15000);
    expect(fetchMock).toHaveBeenCalledTimes(1);
    expect(onError).not.toHaveBeenCalled();
    document.hidden = false;
    document.dispatchEvent(new Event("visibilitychange"));
    document.dispatchEvent(new Event("visibilitychange"));
    expect(fetchMock).toHaveBeenCalledTimes(2);
    stop();
    expect(fetchMock.mock.calls[1]![1].signal?.aborted).toBe(true);
    document.dispatchEvent(new Event("visibilitychange"));
    await vi.advanceTimersByTimeAsync(15000);
    expect(fetchMock).toHaveBeenCalledTimes(2);
    expect(onData).not.toHaveBeenCalled();
    expect(onError).not.toHaveBeenCalled();
  });
});

describe("真实服务的 IIO 契约", () => {
  it("按传感器隔离路径，并以异步任务提交版本化写入", async () => {
    const fetchMock = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ state: "running" }),
    });
    vi.stubGlobal("fetch", fetchMock);
    await httpApi.telemetry("RS485/1");
    const request = {
      key: "feature/sensor_baudrate",
      value: "115200",
      expectedRevision: "revision-1",
    };
    await httpApi.writeIio("RS485/1", request);
    await httpApi.iioOperation("RS485/1", "operation/1");
    expect(fetchMock.mock.calls[0]![0]).toBe(
      "/api/v1/sensors/RS485%2F1/telemetry",
    );
    expect(fetchMock.mock.calls[1]![0]).toBe(
      "/api/v1/sensors/RS485%2F1/iio/operations",
    );
    expect(fetchMock.mock.calls[1]![1].method).toBe("POST");
    expect(JSON.parse(fetchMock.mock.calls[1]![1].body)).toEqual(request);
    expect(fetchMock.mock.calls[2]![0]).toBe(
      "/api/v1/sensors/RS485%2F1/iio/operations/operation%2F1",
    );
  });
  it("切换传感器时的取消信号能终止真实请求", async () => {
    const fetchMock = vi.fn(
      (_url: string, init: RequestInit) =>
        new Promise((_resolve, reject) => {
          init.signal!.addEventListener(
            "abort",
            () => reject(init.signal!.reason),
            { once: true },
          );
        }),
    );
    vi.stubGlobal("fetch", fetchMock);
    const controller = new AbortController();
    const pending = httpApi.telemetry("sensor-1", controller.signal);
    controller.abort();
    await expect(pending).rejects.toHaveProperty("name", "AbortError");
    expect(fetchMock.mock.calls[0]![1].signal?.aborted).toBe(true);
  });
});
