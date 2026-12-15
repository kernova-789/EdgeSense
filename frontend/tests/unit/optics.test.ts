import { describe, expect, it } from "vitest";
import { rimPixels } from "../../src/liquid-glass/edgeRefraction";
import { backdropNeedsVeil } from "../../src/liquid-glass/useBackdrop";

describe("导航边缘折射", () => {
  it("中心不偏移，四边从相反方向采样，圆角同时改变两个分量", () => {
    const map = rimPixels(80, 40, 16);
    const at = (x: number, y: number) => {
      const i = (y * 80 + x) * 4;
      return Array.from(map.subarray(i, i + 4));
    };
    expect(at(40, 20)).toEqual([128, 128, 0, 255]);
    expect(at(0, 20)[0]).toBeGreaterThan(at(5, 20)[0]);
    expect(at(0, 20)[0] + at(79, 20)[0]).toBe(256);
    expect(at(40, 0)[1]).toBeGreaterThan(128);
    expect(at(40, 0)[1] + at(40, 39)[1]).toBe(256);
    expect(at(5, 5)[0]).toBe(at(5, 5)[1]);
    expect(at(5, 5)[0]).toBeGreaterThan(128);
  });

  it("在小于圆角直径的窄栏中也生成有效贴图", () => {
    expect(rimPixels(1, 1, 32)).toEqual(new Uint8ClampedArray([128, 128, 0, 255]));
  });
});

describe("根据壁纸保护前景文字", () => {
  const sample = (...levels: number[]) => new Uint8ClampedArray(
    levels.flatMap(level => [level, level, level, 255]),
  );
  it("识别与文字亮度接近的区域，同时忽略透明像素", () => {
    expect(backdropNeedsVeil(sample(25, 40), false)).toBe(true);
    expect(backdropNeedsVeil(sample(25, 40), true)).toBe(false);
    expect(backdropNeedsVeil(sample(220, 240), false)).toBe(false);
    expect(backdropNeedsVeil(sample(220, 240), true)).toBe(true);
    expect(backdropNeedsVeil(new Uint8ClampedArray([0, 0, 0, 0]), false)).toBe(false);
  });
  it("明暗反差大的区域即使没有极端颜色也应加强遮挡", () => {
    expect(backdropNeedsVeil(sample(125, 230), false)).toBe(true);
    expect(backdropNeedsVeil(sample(10, 125), true)).toBe(true);
  });
});
