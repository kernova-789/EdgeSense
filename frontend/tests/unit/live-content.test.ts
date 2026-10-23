import { describe, expect, it, vi } from "vitest";
import {
  runningAnimations,
  synchronizeContentLayers,
} from "../../src/liquid-glass/liveContent";
import type {
  LiquidContentLayer,
  LiquidGLRenderer,
} from "../../src/liquid-glass/types";

function rectangle(top: number) {
  return {
    x: 20,
    y: top,
    left: 20,
    top,
    right: 1220,
    bottom: top + 3200,
    width: 1200,
    height: 3200,
  } as DOMRect;
}

function contentLayer(states: Array<Partial<Animation>> = []) {
  let rect = rectangle(114);
  const getAnimations = vi.fn(() => states);
  const element = {
    getAnimations,
    getBoundingClientRect: vi.fn(() => rect),
  } as unknown as HTMLElement;
  const update = vi.fn(function (this: LiquidContentLayer, _now: number) {
    this._frameRect = rect;
    this.dirty = false;
    return rect;
  });
  const layer: LiquidContentLayer = {
    el: element,
    animations: 0,
    dirty: true,
    update,
    invalidate: vi.fn(),
  };
  return {
    layer,
    update,
    getAnimations,
    move(top: number) {
      rect = rectangle(top);
      return rect;
    },
  };
}

function rendererWith(layers: LiquidContentLayer[] = []) {
  const prepare = vi.fn(function (this: LiquidGLRenderer) {});
  const render = vi.fn(function (this: LiquidGLRenderer) {});
  const renderer = {
    _contentLayers: layers,
    _prepareContentLayers: prepare,
    render,
  } as unknown as LiquidGLRenderer;
  return { renderer, prepare, render };
}

describe("LiquidGL 内容层动画同步", () => {
  it("只让折射采样范围内的动画持续栅格化，滚动进入后立即变为相关", () => {
    let top = 500;
    const target = {
      closest: () => null,
      getBoundingClientRect: () => ({
        left: 600,
        right: 750,
        top,
        bottom: top + 40,
      }),
    } as unknown as Element;
    const fixture = contentLayer([
      {
        playState: "running",
        effect: { target } as unknown as KeyframeEffect,
      },
    ]);
    const areas = [{ left: 300, top: 0, width: 980, height: 180 }];
    expect(runningAnimations(fixture.layer.el, areas)).toBe(0);
    expect(runningAnimations(fixture.layer.el)).toBe(1);
    top = 120;
    expect(runningAnimations(fixture.layer.el, areas)).toBe(1);
  });
  it("原生浮层的动画不会让被排除的内容持续栅格化", () => {
    const ignored = { closest: vi.fn(() => ({})) } as unknown as Element;
    const painted = { closest: vi.fn(() => null) } as unknown as Element;
    const fixture = contentLayer([
      {
        playState: "running",
        effect: { target: ignored } as unknown as KeyframeEffect,
      },
      {
        playState: "running",
        effect: { target: painted } as unknown as KeyframeEffect,
      },
    ]);
    expect(runningAnimations(fixture.layer.el)).toBe(1);
  });
  it("仅统计仍在运行或等待开始的动画，兼容没有动画查询 API 的浏览器", () => {
    const fixture = contentLayer([
      { playState: "running", pending: false },
      { playState: "paused", pending: true },
      { playState: "finished", pending: false },
      { playState: "idle", pending: false },
      { playState: "paused", pending: false },
    ]);
    expect(runningAnimations(fixture.layer.el)).toBe(2);
    expect(fixture.getAnimations).toHaveBeenCalledWith({ subtree: true });
    expect(runningAnimations({} as HTMLElement)).toBe(0);
  });

  it("接管已有内容层时补上初始化之前已经开始的动画", () => {
    const fixture = contentLayer([
      { playState: "running" },
      { playState: "paused", pending: true },
    ]);
    const { renderer } = rendererWith([fixture.layer]);
    const restore = synchronizeContentLayers(renderer);

    expect(fixture.layer.animations).toBe(2);
    expect(fixture.layer.update).toBe(fixture.update);
    const frame = fixture.layer.update(25);
    expect(fixture.update).toHaveBeenCalledWith(25);
    expect(fixture.update.mock.contexts[0]).toBe(fixture.layer);
    expect(frame).toBe(fixture.layer._frameRect);
    restore();
  });

  it("捕获 GPU 就绪后才创建的内容层，后续 prepare 不重复覆盖事件计数", () => {
    const fixture = contentLayer([{ playState: "running" }]);
    const { renderer, prepare } = rendererWith();
    prepare.mockImplementationOnce(function (this: LiquidGLRenderer) {
      this._contentLayers.push(fixture.layer);
    });
    const restore = synchronizeContentLayers(renderer);

    expect(fixture.getAnimations).not.toHaveBeenCalled();
    renderer._prepareContentLayers();
    expect(prepare.mock.contexts[0]).toBe(renderer);
    expect(fixture.layer.animations).toBe(1);
    const attachedUpdate = fixture.layer.update;
    // Normal start/end events remain the source of truth after attachment.
    fixture.layer.animations = 4;
    renderer._prepareContentLayers();
    expect(fixture.layer.animations).toBe(4);
    expect(fixture.getAnimations).toHaveBeenCalledTimes(1);
    expect(fixture.layer.update).toBe(attachedUpdate);
    restore();
  });

  it("连续滚动始终交给原内容层更新位置与像素，不切换绘制方式", () => {
    const fixture = contentLayer([{ playState: "running" }]);
    const { renderer } = rendererWith([fixture.layer]);
    const restore = synchronizeContentLayers(renderer);

    for (const top of [50, -170, -800]) {
      const rect = fixture.move(top);
      expect(fixture.layer.update(100 + top)).toBe(rect);
      expect(fixture.layer._frameRect).toBe(rect);
    }
    expect(fixture.update).toHaveBeenCalledTimes(3);
    expect(fixture.update.mock.contexts).toEqual([
      fixture.layer,
      fixture.layer,
      fixture.layer,
    ]);
    expect(fixture.layer.dirty).toBe(false);
    expect(fixture.layer.animations).toBe(1);

    const settled = fixture.move(-820);
    expect(fixture.layer.update(500)).toBe(settled);
    expect(fixture.update).toHaveBeenCalledTimes(4);
    expect(fixture.update).toHaveBeenLastCalledWith(500);
    expect(fixture.layer._frameRect).toBe(settled);
    expect(fixture.layer.dirty).toBe(false);
    restore();
  });

  it("初始化 hook 不包装 GPU render 或内容 update，任何时候都正常绘制", () => {
    const fixture = contentLayer();
    const { renderer, render } = rendererWith([fixture.layer]);
    const restore = synchronizeContentLayers(renderer);

    expect(renderer.render).toBe(render);
    expect(fixture.layer.update).toBe(fixture.update);
    renderer.render();
    renderer.render();
    expect(render).toHaveBeenCalledTimes(2);
    expect(render.mock.contexts).toEqual([renderer, renderer]);
    restore();
    expect(renderer.render).toBe(render);
    expect(fixture.layer.update).toBe(fixture.update);
    renderer.render();
    expect(render).toHaveBeenCalledTimes(3);
  });

  it("释放时还原所有原方法，后续渲染器准备不再保留旧实例的包装", () => {
    const first = contentLayer();
    const late = contentLayer([{ playState: "running" }]);
    const { renderer, prepare, render } = rendererWith([first.layer]);
    const restore = synchronizeContentLayers(renderer);
    renderer._contentLayers.push(late.layer);
    renderer._prepareContentLayers();
    expect(first.layer.update).toBe(first.update);
    expect(late.layer.update).toBe(late.update);

    restore();
    expect(renderer._prepareContentLayers).toBe(prepare);
    expect(renderer.render).toBe(render);
    expect(first.layer.update).toBe(first.update);
    expect(late.layer.update).toBe(late.update);
    const untouched = contentLayer([{ playState: "running" }]);
    renderer._contentLayers.push(untouched.layer);
    renderer._prepareContentLayers();
    expect(untouched.layer.update).toBe(untouched.update);
    expect(untouched.layer.animations).toBe(0);
    expect(untouched.getAnimations).not.toHaveBeenCalled();
  });
});
