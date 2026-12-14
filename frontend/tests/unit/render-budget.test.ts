import { describe, expect, it } from "vitest";
import {
  GLASS_MAX_PIXEL_RATIO,
  GLASS_MAX_VIEWPORT_PIXELS,
  resolveGlassPixelRatio,
} from "../../src/liquid-glass/renderBudget";

describe("liquid-gl 渲染像素预算约束", () => {
  it("严格限制在 0.5x DPR 及 524,288 像素预算内，防止 4K/Retina 屏幕拖垮 GPU", () => {
    const fhd = resolveGlassPixelRatio(1920, 1080, 2);
    expect(fhd).toBeLessThanOrEqual(GLASS_MAX_PIXEL_RATIO);
    expect(1920 * 1080 * fhd * fhd).toBeLessThanOrEqual(GLASS_MAX_VIEWPORT_PIXELS + 1);

    const uhd = resolveGlassPixelRatio(3840, 2160, 2);
    expect(uhd).toBeLessThan(GLASS_MAX_PIXEL_RATIO);
    expect(3840 * 2160 * uhd * uhd).toBeLessThanOrEqual(GLASS_MAX_VIEWPORT_PIXELS + 1);

    const mobile = resolveGlassPixelRatio(390, 844, 3);
    expect(mobile).toBe(GLASS_MAX_PIXEL_RATIO);
  });
});
