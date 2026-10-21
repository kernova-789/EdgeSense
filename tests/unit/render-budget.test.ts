import { describe, expect, it } from "vitest";
import {
  contentPixelRatio,
  GLASS_MAX_CONTENT_PIXELS,
  GLASS_MAX_VIEWPORT_PIXELS,
  resolveGlassPixelRatio,
} from "../../src/liquid-glass/renderBudget";

describe("玻璃背景像素预算", () => {
  it("720p 在 Retina 屏上也不会重复放大背景，低 DPR 屏不强行放大", () => {
    expect(resolveGlassPixelRatio(1280, 720, 1)).toBe(0.5);
    expect(resolveGlassPixelRatio(1280, 720, 2)).toBe(0.5);
    expect(resolveGlassPixelRatio(1280, 720, 0.4)).toBe(0.4);
    expect(resolveGlassPixelRatio(1280, 720, Number.NaN)).toBe(0.5);
  });

  it("1080p、4K 和纵向屏的缓冲区均受相同面积预算约束", () => {
    for (const [width, height] of [
      [1920, 1080],
      [3840, 2160],
      [2160, 3840],
    ]) {
      const ratio = resolveGlassPixelRatio(width!, height!, 2);
      expect(width! * height! * ratio ** 2).toBeLessThanOrEqual(
        GLASS_MAX_VIEWPORT_PIXELS + 0.01,
      );
    }
  });

  it("长页面正文缓存受面积限制，不随页面高度无限放大", () => {
    const width = 1400;
    const height = 16000;
    const ratio = contentPixelRatio(width, height);
    expect(width * height * ratio ** 2).toBeCloseTo(
      GLASS_MAX_CONTENT_PIXELS,
      3,
    );
  });
});
