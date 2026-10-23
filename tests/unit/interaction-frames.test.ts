import { describe, expect, it, vi } from "vitest";
import { limitFluidPointerFrames } from "../../src/liquid-glass/interactionFrames";
import type { LiquidGLRenderer } from "../../src/liquid-glass/types";

function fixture(fluid = false, x = 60) {
  const pointer = { active: true, x, y: 60, vx: 1, vy: 1, time: 123 };
  const seen: unknown[] = [];
  const needsFrame = vi.fn(function (this: LiquidGLRenderer) {
    seen.push(this._fluidPointer);
    return !!this._fluidPointer;
  });
  const renderer = {
    _fluidPointer: pointer,
    _needsFrame: needsFrame,
    lenses: [
      {
        options: { interaction: fluid ? "fluid" : "none" },
        rectPx: { left: 20, top: 20, width: 100, height: 100 },
      },
    ],
  } as unknown as LiquidGLRenderer;
  const cleanup = limitFluidPointerFrames(renderer);
  return { renderer, seen, pointer, needsFrame, cleanup };
}
describe("玻璃流体指针的帧调度", () => {
  it("关闭流体后旧全局监听不再强制绘制，原始指针仍保留", () => {
    const { renderer, pointer, seen } = fixture();
    expect(renderer._needsFrame!([])).toBe(false);
    expect(seen).toEqual([null]);
    expect(renderer._fluidPointer).toBe(pointer);
  });
  it("流体透镜之外的鼠标移动不强制绘制", () => {
    const { renderer } = fixture(true, 500);
    expect(renderer._needsFrame!([])).toBe(false);
  });
  it("透镜内流体交互仍使用原始指针", () => {
    const { renderer, pointer, seen } = fixture(true);
    expect(renderer._needsFrame!([])).toBe(true);
    expect(seen).toEqual([pointer]);
  });
  it("非指针原因的绘制仍交由上游决定，异常后也恢复指针", () => {
    const { renderer, pointer, needsFrame } = fixture();
    needsFrame.mockImplementation(() => true);
    expect(renderer._needsFrame!([])).toBe(true);
    needsFrame.mockImplementation(() => {
      throw new Error("backend failed");
    });
    expect(() => renderer._needsFrame!([])).toThrow("backend failed");
    expect(renderer._fluidPointer).toBe(pointer);
  });
  it("清理时恢复上游方法", () => {
    const { renderer, needsFrame, cleanup } = fixture();
    cleanup();
    expect(renderer._needsFrame).toBe(needsFrame);
  });
});
