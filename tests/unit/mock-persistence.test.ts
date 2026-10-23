import { afterEach, expect, it, vi } from "vitest";

afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllGlobals();
  vi.resetModules();
});

it("实时演示读数不逐次写本地存储，用户配置及学习完成仍保存", async () => {
  vi.useFakeTimers();
  const values = new Map<string, string>();
  const setItem = vi.fn((key: string, value: string) => values.set(key, value));
  vi.stubGlobal("localStorage", {
    getItem: (key: string) => values.get(key) ?? null,
    setItem,
  });
  vi.stubGlobal("window", { setInterval, clearInterval });
  const { mockApi } = await import("../../src/api/mock");
  await mockApi.resetDemo();
  setItem.mockClear();
  const update = vi.fn();
  const onError = vi.fn();
  const stop = mockApi.subscribe(update, onError);
  try {
    await vi.advanceTimersByTimeAsync(6000);
    expect(update).toHaveBeenCalledTimes(5);
    expect(setItem).not.toHaveBeenCalled();
    await mockApi.setMonitoring("sensor-1", false);
    expect(
      JSON.parse(values.get("edgesense-demo-v1")!).sensors[0].monitoring,
    ).toBe(false);
    await mockApi.startLearning("sensor-1", "alternating");
    expect(JSON.parse(values.get("edgesense-demo-v1")!).jobs[0].state).toBe(
      "running",
    );
    setItem.mockClear();
    await vi.advanceTimersByTimeAsync(1200 * 24);
    expect(setItem).not.toHaveBeenCalled();
    await vi.advanceTimersByTimeAsync(1200);
    const stored = JSON.parse(values.get("edgesense-demo-v1")!);
    expect(stored.jobs[0]).toMatchObject({ state: "completed", progress: 100 });
    expect(stored.operations[0].message).toContain("学习完成");
    expect(onError).not.toHaveBeenCalled();
  } finally {
    stop();
  }
});
