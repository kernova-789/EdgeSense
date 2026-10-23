import { describe, expect, it } from "vitest";
import {
  DEFAULT_READABILITY,
  normalizeReadability,
  readabilityColors,
} from "../../src/appearance/readability";
import { THEMES, rgb } from "../../src/appearance/themes";

function luminance(hex: string) {
  const values = rgb(hex).map((byte) => {
    const value = byte / 255;
    return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
  });
  return values[0]! * 0.2126 + values[1]! * 0.7152 + values[2]! * 0.0722;
}
function contrast(first: string, second: string) {
  const values = [luminance(first), luminance(second)].sort((a, b) => b - a);
  return (values[0]! + 0.05) / (values[1]! + 0.05);
}
describe("阅读偏好", () => {
  it("损坏或未知存储恢复为完整默认值", () => {
    for (const input of [undefined, null, "large", [], 150, {}])
      expect(normalizeReadability(input)).toEqual(DEFAULT_READABILITY);
    expect(
      normalizeReadability({
        fontScale: "1.5",
        boldText: "true",
        highContrast: 1,
        relaxedSpacing: {},
        opaqueSurfaces: [],
      }),
    ).toEqual(DEFAULT_READABILITY);
  });
  it("字号限制在 100% 到 150%，按 10% 步进，拒绝非有限值", () => {
    for (const [input, expected] of [
      [0, 1],
      [1.14, 1.1],
      [1.16, 1.2],
      [1.9, 1.5],
      [NaN, 1],
      [Infinity, 1],
    ])
      expect(normalizeReadability({ fontScale: input }).fontScale).toBe(
        expected,
      );
  });
  it("独立保留所有阅读选项且忽略未知字段", () => {
    expect(
      normalizeReadability({
        version: 99,
        fontScale: 1.4,
        boldText: true,
        highContrast: true,
        relaxedSpacing: true,
        opaqueSurfaces: true,
        colorTheme: "mono",
      }),
    ).toEqual({
      version: 1,
      fontScale: 1.4,
      boldText: true,
      highContrast: true,
      relaxedSpacing: true,
      opaqueSurfaces: true,
    });
  });
  it("增强对比后，各主题浅深版本的辅助文字在面板与柔和底色上至少达到 4.5:1", () => {
    for (const theme of THEMES)
      for (const mode of ["light", "dark"] as const) {
        const colors = theme[mode];
        const enhanced = readabilityColors(colors, true, mode === "dark");
        for (const token of ["--muted", "--faint"] as const) {
          for (const background of [colors.solid, colors.soft])
            expect(
              contrast(enhanced[token], background),
              `${theme.id} ${mode} ${token}`,
            ).toBeGreaterThanOrEqual(4.5);
        }
        const standard = readabilityColors(colors, false, mode === "dark");
        expect(standard["--muted"]).toBe(colors.muted);
        expect(standard["--faint"]).toBe(colors.faint);
      }
  });
});
