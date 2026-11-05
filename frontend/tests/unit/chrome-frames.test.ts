import { afterEach, describe, expect, it, vi } from "vitest";
import { coalesceChromeFrames } from "../../src/liquid-glass/chromeFrames";
import type { LiquidGLRenderer } from "../../src/liquid-glass/types";

afterEach(() => {
  vi.unstubAllGlobals();
});

function setup() {
  const callbacks = new Map<number, FrameRequestCallback>();
  let id = 0;
  vi.stubGlobal("document", { documentElement: { dataset: { sidebarMotion: "true" } } });
  vi.stubGlobal("requestAnimationFrame", (callback: FrameRequestCallback) => {
    callbacks.set(++id, callback);
    return id;
  });
  vi.stubGlobal("cancelAnimationFrame", (id: number) => callbacks.delete(id));
  const calls: string[] = [];
  const original = vi.fn(() => calls.push("render"));
  const renderer = { render: original } as unknown as LiquidGLRenderer;
  const prepare = vi.fn(() => calls.push("geometry"));
  const cleanup = coalesceChromeFrames(renderer, prepare);
  const flush = () => {
    const pending = [...callbacks.values()];
    callbacks.clear();
    pending.forEach(callback => callback(100));
  };
  return { renderer, original, prepare, cleanup, flush, callbacks, calls };
}

describe("共享玻璃渲染器的侧栏动画调度", () => {
  it("两个透镜的 resize 回调和全局 ticker 合并为一帧，统一几何后再绘制", () => {
    const { renderer, calls, flush, callbacks } = setup();
    renderer.render(); renderer.render(); renderer.render();
    expect(callbacks.size).toBe(1);
    expect(calls).toEqual([]);
    flush();
    expect(calls).toEqual(["geometry", "render"]);
    renderer.render(); flush();
    expect(calls).toEqual(["geometry", "render", "geometry", "render"]);
  });
  it("动画结束立即恢复正常绘制，取消旧请求避免补画一帧", () => {
    const { renderer, original, flush } = setup();
    renderer.render();
    delete document.documentElement.dataset.sidebarMotion;
    renderer.render(); flush();
    expect(original).toHaveBeenCalledTimes(1);
  });
  it("卸载取消待绘制帧并还原上游函数", () => {
    const { renderer, original, cleanup, flush } = setup();
    renderer.render(); cleanup(); flush();
    expect(renderer.render).toBe(original);
    expect(original).not.toHaveBeenCalled();
  });
});
