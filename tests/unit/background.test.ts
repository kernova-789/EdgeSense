import { describe, expect, it } from "vitest";
import {
  DEFAULT_BACKGROUND,
  MAX_BACKGROUND_PIXELS,
  backgroundFilter,
  backgroundSize,
  hasBackgroundFilters,
  normalizeBackground,
} from "../../src/appearance/backgroundTypes";

describe("背景偏好与像素预算", () => {
  it("损坏存储和未知选项回到默认，拒绝字符串数值与非有限数", () => {
    for (const value of [
      null,
      undefined,
      "photo",
      {},
      [],
      {
        source: "https://example.com",
        blur: "24",
        fit: "stretch",
        grayscale: "true",
        brightness: Infinity,
      },
    ])
      expect(normalizeBackground(value)).toEqual(DEFAULT_BACKGROUND);
  });
  it("每种滤镜限制在支持的数值范围，且不带入未知字段", () => {
    expect(
      normalizeBackground({
        source: "custom",
        fit: "contain",
        grayscale: true,
        blur: 1000,
        brightness: 0,
        contrast: -1,
        saturation: 200,
        theme: "iris",
      }),
    ).toEqual({
      version: 1,
      source: "custom",
      fit: "contain",
      grayscale: true,
      blur: 24,
      brightness: 40,
      contrast: 50,
      saturation: 150,
    });
    expect(
      normalizeBackground({
        blur: -100,
        brightness: 10000,
        contrast: 10000,
        saturation: -10,
      }).blur,
    ).toBe(0);
    expect(hasBackgroundFilters(DEFAULT_BACKGROUND)).toBe(false);
    expect(hasBackgroundFilters(normalizeBackground({ grayscale: true }))).toBe(
      true,
    );
    expect(
      backgroundFilter(
        normalizeBackground({ grayscale: true, blur: 8, brightness: 70 }),
      ),
    ).toContain("brightness(0.7)");
  });
  it.each([
    [7680, 4320],
    [4320, 7680],
    [8000, 6000],
    [9000, 80],
    [800, 600],
  ])("%s × %s 始终遵守长边与总像素上限且保持比例", (width, height) => {
    const size = backgroundSize(width, height);
    expect(size.width).toBeLessThanOrEqual(1920);
    expect(size.height).toBeLessThanOrEqual(1920);
    expect(size.width * size.height).toBeLessThanOrEqual(MAX_BACKGROUND_PIXELS);
    expect(
      Math.abs(size.width - (size.height * width) / height),
    ).toBeLessThanOrEqual(Math.max(1, width / height));
  });
  it("小图片不放大，无效尺寸和超大图片被拒绝", () => {
    expect(backgroundSize(160, 90)).toEqual({ width: 160, height: 90 });
    for (const [width, height] of [
      [0, 100],
      [-1, 100],
      [NaN, 100],
      [Infinity, 100],
      [12000, 12000],
    ])
      expect(() => backgroundSize(width!, height!)).toThrow();
  });
});
