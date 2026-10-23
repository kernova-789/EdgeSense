import { readFileSync } from "node:fs";
import { describe, expect, it } from "vitest";
import {
  THEMES,
  getColorTheme,
  normalizeColorTheme,
  rgb,
  themeGlassOverlay,
  themeGlassTint,
  themeWallpaper,
} from "../../src/appearance/themes";
import { contrastRatio, primaryButtonInk } from "../../src/appearance/contrast";

function luminance(hex: string) {
  const channels = rgb(hex).map((byte) => {
    const value = byte / 255;
    return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
  });
  return channels[0]! * 0.2126 + channels[1]! * 0.7152 + channels[2]! * 0.0722;
}
describe("完整配色主题", () => {
  it("提供十六种互不重复的主题", () => {
    expect(THEMES).toHaveLength(16);
    expect(new Set(THEMES.map((theme) => theme.id)).size).toBe(16);
  });

  it("不支持的存储值安全恢复默认，所有已知主题可恢复", () => {
    for (const value of [null, undefined, {}, ["iris"], "__proto__", "unknown"])
      expect(normalizeColorTheme(value)).toBe("lagoon");
    for (const theme of THEMES)
      expect(normalizeColorTheme(theme.id)).toBe(theme.id);
  });

  it("每个主题的浅深背景均为真实本地 SVG，无需远程资源", () => {
    const paths = new Set<string>();
    for (const theme of THEMES) {
      for (const mode of ["light", "dark"] as const) {
        const path = themeWallpaper(theme.id, mode);
        expect(path.startsWith("/")).toBe(true);
        const svg = readFileSync(
          new URL(`../../public${path}`, import.meta.url),
          "utf8",
        );
        expect(svg).toContain("<svg");
        expect(svg).toContain("<path");
        expect(svg).not.toMatch(/https?:\/\/(?!www\.w3\.org)/);
        paths.add(path);
      }
    }
    expect(paths.size).toBe(32);
  });

  it("纯白纯黑主题使用纯色画布和实心面板，辅助文字与边界具有可读对比", () => {
    const mono = getColorTheme("mono");
    const contrast = (a: string, b: string) => {
      const [lighter, darker] = [luminance(a), luminance(b)].sort(
        (first, second) => second - first,
      );
      return (lighter! + 0.05) / (darker! + 0.05);
    };
    for (const mode of ["light", "dark"] as const) {
      const colors = mono[mode];
      const background = mode === "light" ? "#ffffff" : "#000000";
      expect(colors.background).toBe(background);
      expect(colors.solid).toBe(background);
      expect(colors.glass).toBe(background);
      expect(contrast(colors.text, background)).toBe(21);
      expect(colors.accent).toBe(colors.text);
      for (const surface of [colors.solid, colors.soft, colors.accentSoft]) {
        expect(
          contrast(colors.muted, surface),
          `${mode} muted`,
        ).toBeGreaterThanOrEqual(4.5);
        expect(
          contrast(colors.faint, surface),
          `${mode} faint`,
        ).toBeGreaterThanOrEqual(3);
        expect(
          contrast("#777777", surface),
          `${mode} border`,
        ).toBeGreaterThanOrEqual(3);
      }
      const svg = readFileSync(
        new URL(`../../public${themeWallpaper("mono", mode)}`, import.meta.url),
        "utf8",
      );
      expect(svg).toContain(`fill="${background}"`);
      expect(svg.match(/<path\b/g)).toHaveLength(1);
      expect(svg).not.toMatch(/gradient|filter|image|pattern/i);
    }
  });

  it("浅深主题的主要文字都保持足够的对比度", () => {
    for (const theme of THEMES) {
      for (const mode of ["light", "dark"] as const) {
        const colors = theme[mode];
        const [lighter, darker] = [
          luminance(colors.text),
          luminance(colors.solid),
        ].sort((a, b) => b - a);
        expect(
          (lighter! + 0.05) / (darker! + 0.05),
          `${theme.id} ${mode}`,
        ).toBeGreaterThan(7);
      }
    }
  });

  it("所有主题的主要按钮在渐变两端和中间均可读，新六套主题的辅助正文与强调文字也可读", () => {
    for (const theme of THEMES)
      for (const mode of ["light", "dark"] as const) {
        const colors = theme[mode];
        const ink = primaryButtonInk(colors, mode);
        for (const position of [0, 0.25, 0.5, 0.75, 1]) {
          const a = rgb(colors.accent),
            b = rgb(colors.strong);
          const color = `#${a
            .map((c, i) =>
              Math.round(c + (b[i]! - c) * position)
                .toString(16)
                .padStart(2, "0"),
            )
            .join("")}`;
          expect(
            contrastRatio(ink, color),
            `${theme.id} ${mode} button ${position}`,
          ).toBeGreaterThanOrEqual(4.5);
        }
        if (theme.composition === "balanced")
          for (const surface of [colors.solid, colors.soft]) {
            for (const text of [
              colors.text,
              colors.muted,
              colors.faint,
              colors.accent,
              colors.strong,
            ])
              expect(
                contrastRatio(text, surface),
                `${theme.id} ${mode} ${text} on ${surface}`,
              ).toBeGreaterThanOrEqual(4.5);
          }
      }
  });

  it("默认玻璃保持兼容，主题染色归零时完全透明", () => {
    expect(themeGlassTint("lagoon", "light", 1)).toBeUndefined();
    expect(themeGlassOverlay("lagoon", "dark", 1)).toBeUndefined();
    for (const theme of THEMES.slice(1)) {
      for (const mode of ["light", "dark"] as const) {
        expect(themeGlassTint(theme.id, mode, 0)).toMatch(/0\.0000\)$/);
        expect(themeGlassOverlay(theme.id, mode, 0)).toMatch(/0\.0000\)$/);
        expect(themeGlassTint(theme.id, mode, 2, true)).not.toMatch(
          /, 1\.0000\)$/,
        );
      }
    }
  });
});
