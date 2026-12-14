export type GlassTint = "theme" | "neutral" | "ocean" | "violet";
export type GlassClarityTier = "frosted" | "balanced" | "crystal" | "ultra";

export const GLASS_TRANSPARENCY_RANGE = {
  min: 0,
  max: 100,
  step: 1,
} as const;

export interface GlassAppearance {
  /** 0 = thick matte frosted glass, 100 = ultra-clear crystal liquid glass. */
  transparency: number;
  tint: GlassTint;
}

export const DEFAULT_GLASS_APPEARANCE: Readonly<GlassAppearance> =
  Object.freeze({
    transparency: 65,
    tint: "theme",
  });

export function clampTransparency(value: number): number {
  if (!Number.isFinite(value)) return DEFAULT_GLASS_APPEARANCE.transparency;
  return Math.round(
    Math.max(
      GLASS_TRANSPARENCY_RANGE.min,
      Math.min(GLASS_TRANSPARENCY_RANGE.max, value),
    ),
  );
}

export function glassClarityTier(transparency: number): GlassClarityTier {
  const value = clampTransparency(transparency);
  if (value >= 88) return "ultra";
  if (value >= 70) return "crystal";
  if (value >= 34) return "balanced";
  return "frosted";
}

export function glassClarityLabel(transparency: number): string {
  const value = clampTransparency(transparency);
  if (value >= 90) return "极致全透";
  if (value >= 72) return "晶莹透亮";
  if (value >= 42) return "均衡通透";
  if (value >= 18) return "柔雾磨砂";
  return "厚重毛玻璃";
}

/**
 * Normalize persisted glass settings and migrate legacy storage payloads
 * seamlessly into the continuous transmittance model.
 */
export function normalizeGlassAppearance(value: unknown): GlassAppearance {
  const result: GlassAppearance = { ...DEFAULT_GLASS_APPEARANCE };
  if (!value || typeof value !== "object" || Array.isArray(value))
    return result;
  const input = value as Record<string, unknown>;

  if (
    typeof input.tint === "string" &&
    ["theme", "neutral", "ocean", "violet"].includes(input.tint)
  ) {
    result.tint = input.tint as GlassTint;
  }

  if (
    typeof input.transparency === "number" &&
    Number.isFinite(input.transparency)
  ) {
    result.transparency = clampTransparency(input.transparency);
    return result;
  }

  if (typeof input.preset === "string") {
    if (input.preset === "crystal") result.transparency = 88;
    else if (input.preset === "frosted") result.transparency = 20;
    else result.transparency = 65;
    return result;
  }

  // Legacy v1 numeric fields fallback
  const legacyBlur =
    typeof input.blur === "number" && Number.isFinite(input.blur)
      ? input.blur
      : undefined;
  const legacyStrength =
    typeof input.tintStrength === "number" && Number.isFinite(input.tintStrength)
      ? input.tintStrength
      : undefined;
  if (legacyBlur !== undefined || legacyStrength !== undefined) {
    if ((legacyBlur ?? 3) >= 7 || (legacyStrength ?? 1) >= 1.25) {
      result.transparency = 20;
    } else if ((legacyBlur ?? 3) <= 1.5 && (legacyStrength ?? 1) <= 0.6) {
      result.transparency = 88;
    } else {
      result.transparency = 65;
    }
  }
  return result;
}

/**
 * Convert human-intuitive transmittance (0 = matte frosted, 100 = crystal clear)
 * into LiquidGL shader tintStrength (higher = denser tint veil).
 */
export function effectiveTintStrength(appearance: GlassAppearance): number {
  const density = 1 - clampTransparency(appearance.transparency) / 100;
  return Number((0.04 + Math.pow(density, 1.3) * 1.56).toFixed(4));
}

export function resolveGlassOptics(appearance: GlassAppearance) {
  const transparency = clampTransparency(appearance.transparency);
  const t = transparency / 100;
  const d = 1 - t;
  const tier = glassClarityTier(transparency);

  const chromeBlur = Math.round(Math.pow(d, 1.6) * 38);
  const cardBlur = Math.round(2 + Math.pow(d, 1.55) * 36);
  const shaderBlur = Math.round(Math.pow(d, 1.6) * 14);
  const frost =
    d <= 0.2
      ? 0
      : Number((Math.pow((d - 0.2) / 0.8, 1.4) * 2.6).toFixed(3));
  const aberration =
    t <= 0.25
      ? 0
      : Number((Math.pow((t - 0.25) / 0.75, 1.3) * 0.24).toFixed(4));

  const refraction = Number((0.003 + Math.pow(t, 1.3) * 0.041).toFixed(4));
  const bevelDepth = Number((0.02 + Math.pow(t, 1.2) * 0.12).toFixed(4));
  const bevelWidth = Number((0.1 + t * 0.18).toFixed(3));
  const magnify = Number((1 + Math.pow(t, 1.6) * 0.05).toFixed(4));
  const highlight = Number((0.45 + Math.pow(t, 1.15) * 1.45).toFixed(3));
  const specularStrength = Number((0.22 + Math.pow(t, 1.1) * 0.88).toFixed(3));
  const opticalOpacity = Number((0.06 + Math.pow(t, 1.25) * 0.78).toFixed(3));
  const saturate = Number((1.15 + t * 1.0).toFixed(2));
  const brightnessLight = Number((1.0 + t * 0.1).toFixed(3));
  const brightnessDark = Number((1.0 + t * 0.14).toFixed(3));
  const ambientOpacity = Number((0.62 + t * 0.38).toFixed(3));

  const interactive = t >= 0.35;

  return {
    tier,
    transparency,
    density: d,
    tintStrength: effectiveTintStrength(appearance),
    refraction,
    blur: shaderBlur,
    bevelDepth,
    bevelWidth,
    highlight,
    aberration,
    frost,
    magnify,
    fluid: interactive,
    specular: interactive,
    interactionStrength: interactive
      ? Number((0.08 + t * 0.12).toFixed(3))
      : 0,
    interactionRadius: Number((0.18 + t * 0.14).toFixed(3)),
    interactionViscosity: Number((0.88 - t * 0.12).toFixed(3)),
    chromeBlur,
    cardBlur,
    saturate,
    brightnessLight,
    brightnessDark,
    opticalOpacity,
    specularStrength,
    ambientOpacity,
  };
}

function tintBaseRgb(tint: GlassTint, dark: boolean, fallback: boolean): number[] {
  const shaderColors: Record<GlassTint, number[]> = {
    theme: dark
      ? fallback
        ? [22, 37, 54]
        : [20, 30, 46]
      : fallback
        ? [248, 252, 255]
        : [244, 250, 255],
    neutral: [255, 255, 255],
    ocean: [150, 245, 225],
    violet: [210, 175, 255],
  };
  const fallbackColors: Record<GlassTint, number[]> = {
    theme: shaderColors.theme,
    neutral: dark ? [32, 37, 44] : [244, 246, 249],
    ocean: dark ? [22, 64, 68] : [216, 246, 240],
    violet: dark ? [56, 42, 82] : [237, 226, 252],
  };
  return fallback ? fallbackColors[tint] : shaderColors[tint];
}

export function glassTintColor(
  appearance: GlassAppearance,
  dark: boolean,
  fallback = false,
) {
  const density = 1 - clampTransparency(appearance.transparency) / 100;
  const rgb = tintBaseRgb(appearance.tint, dark, fallback);
  const dCurve = Math.pow(density, 1.35);
  const alpha = fallback
    ? dark
      ? 0.04 + dCurve * 0.88
      : 0.025 + dCurve * 0.895
    : dark
      ? 0.02 + dCurve * 0.48
      : 0.015 + dCurve * 0.34;
  return `rgba(${rgb.join(", ")}, ${Math.min(0.95, Math.max(0.015, alpha)).toFixed(4)})`;
}

/** A transparent surface dye makes named hues visible even on dark content. */
export function glassTintOverlay(appearance: GlassAppearance, dark: boolean) {
  const strength = effectiveTintStrength(appearance);
  const dyes: Record<GlassTint, { rgb: number[]; alpha: number }> = {
    theme: { rgb: [0, 0, 0], alpha: 0 },
    neutral: {
      rgb: dark ? [155, 165, 178] : [236, 240, 245],
      alpha: dark ? 0.06 : 0.04,
    },
    ocean: { rgb: [49, 190, 166], alpha: dark ? 0.14 : 0.11 },
    violet: { rgb: [163, 111, 231], alpha: dark ? 0.15 : 0.11 },
  };
  const dye = dyes[appearance.tint];
  return `rgba(${dye.rgb.join(", ")}, ${Math.min(0.45, dye.alpha * strength).toFixed(4)})`;
}

export interface GlassSurfaceCssVars {
  "--glass-blur": string;
  "--glass-mobile-blur": string;
  "--glass-menu-blur": string;
  "--glass-fallback-blur": string;
  "--glass-chrome-blur": string;
  "--glass-chrome-saturate": string;
  "--glass-chrome-brightness": string;
  "--glass-chrome-fill": string;
  "--glass-optical-opacity": string;
  "--glass-ambient-opacity": string;
  "--glass-card-surface": string;
  "--glass-card-blur": string;
  "--glass-card-saturate": string;
  "--glass-card-brightness": string;
  "--glass-card-border": string;
  "--glass-card-shadow": string;
  "--glass-rim": string;
  "--glass-glint": string;
  "--glass-inset-top": string;
  "--glass-inset-side": string;
  "--glass-inset-bottom": string;
  "--glass-inner-glow": string;
  "--glass-specular-opacity": string;
}

function parseHexRgb(hex: string | undefined, fallback: number[]): number[] {
  if (!hex || !/^#[0-9a-fA-F]{6}$/.test(hex)) return fallback;
  return [
    parseInt(hex.slice(1, 3), 16),
    parseInt(hex.slice(3, 5), 16),
    parseInt(hex.slice(5, 7), 16),
  ];
}

/**
 * Derive all CSS custom properties that drive floating chrome (sidebar, topbar,
 * live preview) and workspace cards smoothly from 0% matte frosted to 100%
 * crystal-clear liquid glass.
 */
export function deriveGlassSurfaceVars(
  appearance: GlassAppearance,
  dark: boolean,
  themeSolidHex?: string,
  themeBalanced = false,
): GlassSurfaceCssVars {
  const resolved = resolveGlassOptics(appearance);
  const { density, specularStrength } = resolved;

  const chromeRgb =
    appearance.tint === "theme"
      ? parseHexRgb(
          themeSolidHex,
          dark ? [22, 37, 54] : [248, 252, 255],
        )
      : tintBaseRgb(appearance.tint, dark, true);

  const cardRgb = parseHexRgb(
    themeSolidHex,
    dark ? [24, 38, 54] : [252, 254, 255],
  );

  // Compositor glass veil sits over the WebGL2 refraction layer; at 100% it drops
  // to near-zero so the glass looks crystal-clear and luminous.
  const dChrome = Math.pow(density, 1.35);
  const chromeFillAlpha = Math.min(
    0.92,
    Math.max(0.015, (dark ? 0.025 : 0.015) + dChrome * (dark ? 0.875 : 0.885)),
  );

  // Workspace cards smoothly range from 94% matte frosted down to ~8-10% ultra-clear glass.
  const dCard = Math.pow(density, 1.3);
  const balancedBoost = themeBalanced ? 0.06 : 0;
  const cardAlpha = Math.min(
    0.96,
    Math.max(
      0.08,
      (dark ? 0.1 : 0.08) + dCard * (dark ? 0.84 : 0.86) + balancedBoost,
    ),
  );

  const brightness = dark ? resolved.brightnessDark : resolved.brightnessLight;
  const specClamped = Math.min(1, specularStrength);
  const rimAlpha = Math.min(
    0.98,
    (dark ? 0.42 : 0.96) * (0.35 + 0.65 * specClamped),
  );
  const glintAlpha = Math.min(
    0.62,
    (dark ? 0.18 : 0.44) * specClamped,
  );
  const insetTopAlpha = Math.min(
    1,
    (dark ? 0.42 : 0.98) * (0.32 + 0.68 * specClamped),
  );
  const insetSideAlpha = Math.min(
    0.78,
    (dark ? 0.22 : 0.66) * specClamped,
  );
  const insetBottomAlpha = Math.min(
    0.55,
    (dark ? 0.18 : 0.48) * specClamped,
  );
  const innerGlowAlpha = Math.min(
    0.34,
    (dark ? 0.1 : 0.28) * specClamped,
  );

  const cardBorderAlpha = Math.min(
    0.96,
    (dark ? 0.3 : 0.92) * (0.35 + 0.65 * specClamped),
  );
  const cardShadow = dark
    ? `0 14px 38px rgba(0, 6, 18, ${(0.22 + 0.1 * specClamped).toFixed(3)}), inset 0 1.5px 1px rgba(232, 246, 255, ${(0.1 + 0.28 * specClamped).toFixed(3)}), inset 1px 0 0.5px rgba(210, 236, 255, ${(0.04 + 0.14 * specClamped).toFixed(3)}), inset 0 -1.5px 2px rgba(160, 210, 245, ${(0.04 + 0.12 * specClamped).toFixed(3)})`
    : `0 12px 34px rgba(20, 48, 76, ${(0.055 + 0.055 * specClamped).toFixed(3)}), 0 1px 3px rgba(20, 48, 76, 0.03), inset 0 1.5px 1px rgba(255, 255, 255, ${(0.45 + 0.52 * specClamped).toFixed(3)}), inset 1px 0 0.5px rgba(255, 255, 255, ${(0.14 + 0.44 * specClamped).toFixed(3)}), inset 0 -1.5px 2px rgba(255, 255, 255, ${(0.12 + 0.32 * specClamped).toFixed(3)})`;

  return {
    "--glass-blur": `${resolved.blur}px`,
    "--glass-mobile-blur": `${Math.max(2, Math.round(resolved.chromeBlur * 0.75))}px`,
    "--glass-menu-blur": `${Math.max(6, resolved.chromeBlur)}px`,
    "--glass-fallback-blur": `${resolved.chromeBlur}px`,
    "--glass-chrome-blur": `${resolved.chromeBlur}px`,
    "--glass-chrome-saturate": String(resolved.saturate),
    "--glass-chrome-brightness": String(brightness),
    "--glass-chrome-fill": `rgba(${chromeRgb.join(", ")}, ${chromeFillAlpha.toFixed(4)})`,
    "--glass-optical-opacity": String(resolved.opticalOpacity),
    "--glass-ambient-opacity": String(resolved.ambientOpacity),
    "--glass-card-surface": `rgba(${cardRgb.join(", ")}, ${cardAlpha.toFixed(4)})`,
    "--glass-card-blur": `${resolved.cardBlur}px`,
    "--glass-card-saturate": String(resolved.saturate),
    "--glass-card-brightness": String(brightness),
    "--glass-card-border": dark
      ? `rgba(218, 240, 255, ${cardBorderAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${cardBorderAlpha.toFixed(4)})`,
    "--glass-card-shadow": cardShadow,
    "--glass-rim": dark
      ? `rgba(218, 240, 255, ${rimAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${rimAlpha.toFixed(4)})`,
    "--glass-glint": dark
      ? `rgba(228, 244, 255, ${glintAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${glintAlpha.toFixed(4)})`,
    "--glass-inset-top": dark
      ? `rgba(235, 248, 255, ${insetTopAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${insetTopAlpha.toFixed(4)})`,
    "--glass-inset-side": dark
      ? `rgba(220, 240, 255, ${insetSideAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${insetSideAlpha.toFixed(4)})`,
    "--glass-inset-bottom": dark
      ? `rgba(170, 215, 248, ${insetBottomAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${insetBottomAlpha.toFixed(4)})`,
    "--glass-inner-glow": dark
      ? `rgba(215, 242, 255, ${innerGlowAlpha.toFixed(4)})`
      : `rgba(255, 255, 255, ${innerGlowAlpha.toFixed(4)})`,
    "--glass-specular-opacity": specClamped.toFixed(3),
  };
}
