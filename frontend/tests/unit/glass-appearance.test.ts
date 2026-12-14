import { describe, expect, it } from "vitest";
import {
  DEFAULT_GLASS_APPEARANCE,
  clampTransparency,
  deriveGlassSurfaceVars,
  effectiveTintStrength,
  glassClarityLabel,
  glassClarityTier,
  normalizeGlassAppearance,
  resolveGlassOptics,
  type GlassAppearance,
} from "../../src/liquid-glass/appearance";

function parseRgbaAlpha(rgba: string): number {
  const match = rgba.match(/rgba\(\s*\d+,\s*\d+,\s*\d+,\s*([0-9.]+)\s*\)/);
  if (!match) throw new Error(`Expected rgba string, got: ${rgba}`);
  return Number(match[1]);
}

function parsePx(value: string): number {
  return Number.parseFloat(value);
}

describe("continuous glass transmittance optics (0% to 100%)", () => {
  it("monotonically increases refraction/clarity and lowers blur/frost from 0% to 100%", () => {
    const levels = [0, 25, 50, 75, 90, 100];
    const resolved = levels.map((transparency) =>
      resolveGlassOptics({ transparency, tint: "theme" }),
    );

    for (let i = 1; i < resolved.length; i++) {
      expect(resolved[i]!.refraction).toBeGreaterThan(resolved[i - 1]!.refraction);
      expect(resolved[i]!.bevelDepth).toBeGreaterThan(resolved[i - 1]!.bevelDepth);
      expect(resolved[i]!.specularStrength).toBeGreaterThan(
        resolved[i - 1]!.specularStrength,
      );
      expect(resolved[i]!.opticalOpacity).toBeGreaterThan(
        resolved[i - 1]!.opticalOpacity,
      );
      expect(resolved[i]!.chromeBlur).toBeLessThanOrEqual(
        resolved[i - 1]!.chromeBlur,
      );
      expect(resolved[i]!.cardBlur).toBeLessThanOrEqual(
        resolved[i - 1]!.cardBlur,
      );
      expect(resolved[i]!.tintStrength).toBeLessThan(
        resolved[i - 1]!.tintStrength,
      );
    }

    // Extremes: 0% is thick matte frosted, 100% is ultra crystal-clear
    const frosted = resolved[0]!;
    const ultra = resolved[resolved.length - 1]!;
    expect(frosted.chromeBlur).toBeGreaterThanOrEqual(34);
    expect(frosted.frost).toBeGreaterThan(2);
    expect(frosted.tier).toBe("frosted");

    expect(ultra.chromeBlur).toBe(0);
    expect(ultra.cardBlur).toBeLessThanOrEqual(2);
    expect(ultra.frost).toBe(0);
    expect(ultra.refraction).toBeGreaterThanOrEqual(0.04);
    expect(ultra.ambientOpacity).toBe(1);
    expect(ultra.tier).toBe("ultra");
  });

  it("reaches genuinely crystal-clear low alpha at 100% and dense frosted alpha at 0%", () => {
    for (const dark of [false, true]) {
      const solidHex = dark ? "#1b2c3c" : "#f8fafc";
      const at0 = deriveGlassSurfaceVars(
        { transparency: 0, tint: "theme" },
        dark,
        solidHex,
      );
      const at50 = deriveGlassSurfaceVars(
        { transparency: 50, tint: "theme" },
        dark,
        solidHex,
      );
      const at100 = deriveGlassSurfaceVars(
        { transparency: 100, tint: "theme" },
        dark,
        solidHex,
      );

      expect(parseRgbaAlpha(at0["--glass-chrome-fill"])).toBeGreaterThanOrEqual(0.85);
      expect(parseRgbaAlpha(at0["--glass-card-surface"])).toBeGreaterThanOrEqual(0.9);
      expect(parsePx(at0["--glass-chrome-blur"])).toBeGreaterThanOrEqual(34);

      expect(parseRgbaAlpha(at50["--glass-chrome-fill"])).toBeLessThan(
        parseRgbaAlpha(at0["--glass-chrome-fill"]),
      );
      expect(parseRgbaAlpha(at100["--glass-chrome-fill"])).toBeLessThanOrEqual(0.03);
      expect(parseRgbaAlpha(at100["--glass-card-surface"])).toBeLessThanOrEqual(0.11);
      expect(parsePx(at100["--glass-chrome-blur"])).toBe(0);
      expect(parsePx(at100["--glass-card-blur"])).toBeLessThanOrEqual(2);
    }

    expect(
      effectiveTintStrength({ transparency: 100, tint: "theme" }),
    ).toBeLessThanOrEqual(0.05);
  });

  it("maps clarity labels and tiers cleanly across the full range", () => {
    expect(glassClarityTier(0)).toBe("frosted");
    expect(glassClarityTier(50)).toBe("balanced");
    expect(glassClarityTier(75)).toBe("crystal");
    expect(glassClarityTier(95)).toBe("ultra");

    expect(glassClarityLabel(5)).toBe("厚重毛玻璃");
    expect(glassClarityLabel(55)).toBe("均衡通透");
    expect(glassClarityLabel(100)).toBe("极致全透");
  });

  it("clamps invalid inputs and migrates legacy stored payloads cleanly", () => {
    expect(clampTransparency(-10)).toBe(0);
    expect(clampTransparency(140)).toBe(100);
    expect(clampTransparency(74.6)).toBe(75);
    expect(clampTransparency(Number.NaN)).toBe(
      DEFAULT_GLASS_APPEARANCE.transparency,
    );

    expect(normalizeGlassAppearance(null)).toEqual(DEFAULT_GLASS_APPEARANCE);

    expect(
      normalizeGlassAppearance({ preset: "crystal", tint: "ocean" }),
    ).toEqual<GlassAppearance>({ transparency: 88, tint: "ocean" });

    expect(
      normalizeGlassAppearance({ preset: "frosted", tint: "neutral" }),
    ).toEqual<GlassAppearance>({ transparency: 20, tint: "neutral" });

    expect(
      normalizeGlassAppearance({ blur: 10, tintStrength: 1.4, tint: "violet" }),
    ).toEqual<GlassAppearance>({ transparency: 20, tint: "violet" });

    expect(
      normalizeGlassAppearance({ transparency: 100, tint: "theme" }),
    ).toEqual<GlassAppearance>({ transparency: 100, tint: "theme" });
  });
});
