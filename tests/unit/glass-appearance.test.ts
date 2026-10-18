import { describe, expect, it } from "vitest";
import {
  DEFAULT_GLASS_APPEARANCE,
  GLASS_PRESETS,
  glassTintColor,
  glassTintOverlay,
  matchingGlassPreset,
  normalizeGlassAppearance,
  type GlassTint,
} from "../../src/liquid-glass/appearance";

const tintNames: GlassTint[] = ["theme", "neutral", "ocean", "violet"];

function rgba(color: string) {
  const match = /^rgba\(([^)]+)\)$/.exec(color);
  expect(match).not.toBeNull();
  return match![1].split(",").map(Number);
}

describe("玻璃偏好的输入边界", () => {
  it("损坏或不支持的存储结构恢复默认值", () => {
    for (const value of [undefined, null, false, 42, "{broken", [], [1]]) {
      expect(normalizeGlassAppearance(value)).toEqual(DEFAULT_GLASS_APPEARANCE);
    }
  });

  it("非有限数值和字符串不进入光学参数", () => {
    for (const refraction of [NaN, Infinity, -Infinity, "0.05", null, true]) {
      expect(normalizeGlassAppearance({ refraction }).refraction).toBe(
        DEFAULT_GLASS_APPEARANCE.refraction,
      );
    }
    expect(
      normalizeGlassAppearance({
        tint: ["ocean"],
        fluid: "false",
        specular: 1,
      }),
    ).toEqual(DEFAULT_GLASS_APPEARANCE);
  });

  it("过大和过小的数值受限，边缘宽度始终保持正值", () => {
    const appearance = normalizeGlassAppearance({
      refraction: 99,
      bevelDepth: -1,
      bevelWidth: 0,
      magnify: 0,
      interactionRadius: 99,
      tintStrength: 99,
    });
    expect(appearance).toMatchObject({
      refraction: 0.06,
      bevelDepth: 0,
      bevelWidth: 0.02,
      magnify: 0.85,
      interactionRadius: 0.8,
      tintStrength: 2,
    });
    expect(
      normalizeGlassAppearance({ bevelWidth: -100 }).bevelWidth,
    ).toBeGreaterThan(0);
  });

  it("非滑块步长的存储数值被规整且重复读取不漂移", () => {
    const appearance = normalizeGlassAppearance({
      refraction: 0.0124,
      bevelWidth: 0.136,
      tintStrength: 0.73,
      frost: 0.84,
      magnify: 1.057,
    });
    expect(appearance).toMatchObject({
      refraction: 0.012,
      bevelWidth: 0.14,
      tintStrength: 0.75,
      frost: 0.8,
      magnify: 1.06,
    });
    expect(normalizeGlassAppearance(appearance)).toEqual(appearance);
  });
});

describe("玻璃预设与色调", () => {
  it("所有预设经存储校验后仍能识别", () => {
    for (const preset of GLASS_PRESETS) {
      expect(matchingGlassPreset(normalizeGlassAppearance(preset.values))).toBe(
        preset.id,
      );
    }
  });

  it("光学数值、色调或交互开关改变后识别为自定义", () => {
    for (const changes of [
      { refraction: 0.02 },
      { tint: "ocean" },
      { fluid: false },
      { specular: true },
    ]) {
      expect(matchingGlassPreset(normalizeGlassAppearance(changes))).toBe(
        "custom",
      );
    }
  });

  it("主题色调随明暗和降级模式选择合适的透明度", () => {
    const appearance = normalizeGlassAppearance({});
    expect(glassTintColor(appearance, false)).toBe(
      "rgba(242, 248, 255, 0.1800)",
    );
    expect(glassTintColor(appearance, true)).toBe("rgba(24, 32, 48, 0.3400)");
    expect(glassTintColor(appearance, false, true)).toBe(
      "rgba(245, 250, 255, 0.6400)",
    );
    expect(glassTintColor(appearance, true, true)).toBe(
      "rgba(24, 40, 58, 0.7400)",
    );
  });

  it("染色可完全透明，最高强度的降级玻璃仍保留透明度", () => {
    const transparent = normalizeGlassAppearance({ tintStrength: 0 });
    const strongest = normalizeGlassAppearance({ tintStrength: 2 });
    expect(glassTintColor(transparent, true)).toMatch(/, 0\.0000\)$/);
    expect(glassTintColor(strongest, true, true)).toMatch(/, 0\.9500\)$/);
    expect(glassTintColor(strongest, false, true)).toMatch(/, 0\.9500\)$/);
  });

  it("跟随主题默认不增加表面染色，命名色调彼此不同", () => {
    for (const dark of [false, true]) {
      expect(rgba(glassTintOverlay(DEFAULT_GLASS_APPEARANCE, dark))[3]).toBe(0);
      const namedColors = tintNames
        .slice(1)
        .map((tint) =>
          glassTintOverlay(normalizeGlassAppearance({ tint }), dark),
        );
      expect(new Set(namedColors).size).toBe(3);
      for (const color of namedColors)
        expect(rgba(color)[3]).toBeGreaterThan(0);
    }
  });

  it("染色深度为零时，所有色调都不增加表面颜色", () => {
    for (const tint of tintNames) {
      const appearance = normalizeGlassAppearance({ tint, tintStrength: 0 });
      for (const dark of [false, true]) {
        expect(rgba(glassTintOverlay(appearance, dark))[3]).toBe(0);
        expect(rgba(glassTintColor(appearance, dark))[3]).toBe(0);
      }
    }
  });

  it("最大染色深度仍透出超过一半的背景", () => {
    for (const tint of tintNames) {
      const appearance = normalizeGlassAppearance({ tint, tintStrength: 2 });
      for (const dark of [false, true]) {
        const alpha = rgba(glassTintOverlay(appearance, dark))[3];
        expect(alpha).toBeGreaterThanOrEqual(0);
        expect(alpha).toBeLessThan(0.5);
        if (tint !== "theme") expect(alpha).toBeGreaterThan(0);
      }
    }
  });

  it("中性乘色保持白色，明暗主题都不会把背景额外压黑", () => {
    for (const tintStrength of [0, 1, 2]) {
      const appearance = normalizeGlassAppearance({
        tint: "neutral",
        tintStrength,
      });
      for (const dark of [false, true]) {
        expect(rgba(glassTintColor(appearance, dark)).slice(0, 3)).toEqual([
          255, 255, 255,
        ]);
      }
    }
  });
});
