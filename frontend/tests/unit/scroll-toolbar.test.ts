import { describe, expect, it } from "vitest";
import { createToolbarScrollState } from "../../src/appearance/scrollToolbar";

describe("工具栏滚动方向", () => {
  it("离开顶部并明显向下时才收起", () => {
    const state = createToolbarScrollState();
    expect(state.update(20)).toBe(false);
    expect(state.update(60)).toBe(false);
    expect(state.update(100)).toBe(true);
  });
  it("向上累计到阈值恢复，轻微反向滚动不会闪烁", () => {
    const state = createToolbarScrollState();
    state.update(200);
    expect(state.update(196)).toBe(true);
    expect(state.update(190)).toBe(true);
    expect(state.update(183)).toBe(false);
    expect(state.update(188)).toBe(false);
    expect(state.update(194)).toBe(false);
    expect(state.update(208)).toBe(true);
  });
  it("触控板来回抖动不累计成单方向手势", () => {
    const state = createToolbarScrollState();
    state.reset(200);
    for (const top of [202, 200, 203, 201, 204, 200])
      expect(state.update(top)).toBe(false);
  });
  it("回到顶部和负向回弹总是恢复完整栏", () => {
    const state = createToolbarScrollState();
    state.update(300);
    expect(state.update(24)).toBe(false);
    expect(state.update(-10)).toBe(false);
  });
  it("手动展开以当前位置重新计数，不立刻折叠", () => {
    const state = createToolbarScrollState();
    state.update(400);
    state.reset(400);
    expect(state.update(405)).toBe(false);
    expect(state.update(425)).toBe(true);
  });
  it("路由切换重置后不会继承上个页面方向", () => {
    const state = createToolbarScrollState();
    state.update(800);
    state.reset();
    expect(state.update(30)).toBe(false);
    expect(state.update(100)).toBe(true);
  });
});
