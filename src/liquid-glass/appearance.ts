export const GLASS_RANGES = {
  refraction: { min: 0, max: 0.06, step: 0.001 },
  blur: { min: 0, max: 16, step: 1 },
  tintStrength: { min: 0, max: 2, step: 0.05 },
  bevelDepth: { min: 0, max: 0.15, step: 0.001 },
  bevelWidth: { min: 0.02, max: 0.4, step: 0.01 },
  highlight: { min: 0, max: 2, step: 0.05 },
  aberration: { min: 0, max: 0.5, step: 0.005 },
  frost: { min: 0, max: 4, step: 0.1 },
  magnify: { min: 0.85, max: 1.2, step: 0.01 },
  interactionStrength: { min: 0, max: 0.6, step: 0.01 },
  interactionRadius: { min: 0.1, max: 0.8, step: 0.01 },
  interactionViscosity: { min: 0, max: 1, step: 0.01 },
} as const;

export type GlassNumericKey = keyof typeof GLASS_RANGES;
export type GlassTint = "theme" | "neutral" | "ocean" | "violet";
export type GlassAppearance = Record<GlassNumericKey, number> & {
  tint: GlassTint;
  fluid: boolean;
  specular: boolean;
};

export const DEFAULT_GLASS_APPEARANCE: Readonly<GlassAppearance> = {
  refraction: 0.008,
  blur: 3,
  tintStrength: 1,
  bevelDepth: 0.065,
  bevelWidth: 0.16,
  highlight: 1,
  aberration: 0.055,
  frost: 0,
  magnify: 1,
  interactionStrength: 0.12,
  interactionRadius: 0.22,
  interactionViscosity: 0.8,
  tint: "theme",
  fluid: true,
  specular: false,
};

export const GLASS_PRESETS = [
  {
    id: "classic",
    name: "经典通透",
    description: "清晰、克制的日常质感",
    values: { ...DEFAULT_GLASS_APPEARANCE },
  },
  {
    id: "clear",
    name: "轻盈清透",
    description: "更少染色，更轻的边缘",
    values: {
      ...DEFAULT_GLASS_APPEARANCE,
      refraction: 0.005,
      blur: 1,
      tintStrength: 0.45,
      bevelDepth: 0.035,
      bevelWidth: 0.1,
      highlight: 0.7,
      aberration: 0.025,
      interactionStrength: 0.08,
    },
  },
  {
    id: "frosted",
    name: "柔雾磨砂",
    description: "柔和散射，更沉静的层次",
    values: {
      ...DEFAULT_GLASS_APPEARANCE,
      refraction: 0.006,
      blur: 9,
      tintStrength: 1.35,
      bevelDepth: 0.045,
      bevelWidth: 0.22,
      highlight: 0.8,
      aberration: 0.015,
      frost: 0.8,
      fluid: false,
    },
  },
] as const;

export interface GlassControl {
  key: GlassNumericKey;
  label: string;
  description: string;
  unit?: "px" | "times";
}

export const BASIC_GLASS_CONTROLS: GlassControl[] = [
  {
    key: "refraction",
    label: "折射强度",
    description: "光线穿过玻璃时的偏移程度",
  },
  {
    key: "blur",
    label: "柔化程度",
    description: "柔化玻璃后的画面，文字保持清晰",
    unit: "px",
  },
  { key: "tintStrength", label: "染色深度", description: "玻璃底色的浓淡" },
  { key: "bevelDepth", label: "边缘厚度", description: "边缘的凸起与透镜感" },
  {
    key: "bevelWidth",
    label: "边缘宽度",
    description: "折射从边缘向内延伸的范围",
  },
  {
    key: "highlight",
    label: "边缘高光",
    description: "轮廓和表面反光的明亮程度",
  },
];
export const ADVANCED_GLASS_CONTROLS: GlassControl[] = [
  {
    key: "aberration",
    label: "色散强度",
    description: "边缘光线分离出的彩色轮廓",
  },
  {
    key: "frost",
    label: "磨砂程度",
    description: "增加细微的颗粒与光线散射",
  },
  {
    key: "magnify",
    label: "背景放大",
    description: "玻璃下方画面的放大倍率",
    unit: "times",
  },
  {
    key: "interactionStrength",
    label: "形变强度",
    description: "鼠标或手指划过时的形变程度",
  },
  {
    key: "interactionRadius",
    label: "形变范围",
    description: "触摸影响到的玻璃区域大小",
  },
  {
    key: "interactionViscosity",
    label: "回弹阻尼",
    description: "越高越黏稠，回弹越缓慢",
  },
];

/** Validate persisted values before any value can become a GPU uniform. */
export function normalizeGlassAppearance(value: unknown): GlassAppearance {
  const result = { ...DEFAULT_GLASS_APPEARANCE };
  if (!value || typeof value !== "object" || Array.isArray(value))
    return result;
  const input = value as Record<string, unknown>;
  for (const key of Object.keys(GLASS_RANGES) as GlassNumericKey[]) {
    const number = input[key];
    if (typeof number !== "number" || !Number.isFinite(number)) continue;
    const { min, max, step } = GLASS_RANGES[key];
    const clamped = Math.max(min, Math.min(max, number));
    result[key] = Number(
      (min + Math.round((clamped - min) / step) * step).toFixed(5),
    );
  }
  if (
    typeof input.tint === "string" &&
    ["theme", "neutral", "ocean", "violet"].includes(input.tint)
  )
    result.tint = input.tint as GlassTint;
  if (typeof input.fluid === "boolean") result.fluid = input.fluid;
  if (typeof input.specular === "boolean") result.specular = input.specular;
  return result;
}

export function matchingGlassPreset(value: GlassAppearance) {
  return (
    GLASS_PRESETS.find((preset) =>
      Object.keys(DEFAULT_GLASS_APPEARANCE).every(
        (key) =>
          value[key as keyof GlassAppearance] ===
          preset.values[key as keyof GlassAppearance],
      ),
    )?.id ?? "custom"
  );
}

export function glassTintColor(
  appearance: GlassAppearance,
  dark: boolean,
  fallback = false,
) {
  const shaderColors: Record<GlassTint, number[]> = {
    theme: dark
      ? fallback
        ? [24, 40, 58]
        : [24, 32, 48]
      : fallback
        ? [245, 250, 255]
        : [242, 248, 255],
    // LiquidGL multiplies the sampled background by these RGB values.
    // White is neutral; near-black dyes erase hue on a dark background.
    neutral: [255, 255, 255],
    ocean: [150, 245, 225],
    violet: [210, 175, 255],
  };
  const fallbackColors: Record<GlassTint, number[]> = {
    theme: shaderColors.theme,
    neutral: dark ? [35, 39, 46] : [239, 241, 244],
    ocean: dark ? [27, 72, 74] : [211, 244, 237],
    violet: dark ? [65, 48, 90] : [234, 221, 252],
  };
  const colors = fallback ? fallbackColors : shaderColors;
  const base = fallback ? (dark ? 0.74 : 0.64) : dark ? 0.34 : 0.18;
  return `rgba(${colors[appearance.tint].join(", ")}, ${Math.min(0.95, base * appearance.tintStrength).toFixed(4)})`;
}

/** A transparent surface dye makes named hues visible even on dark content. */
export function glassTintOverlay(appearance: GlassAppearance, dark: boolean) {
  const dyes: Record<GlassTint, { rgb: number[]; alpha: number }> = {
    theme: { rgb: [0, 0, 0], alpha: 0 },
    neutral: {
      rgb: dark ? [145, 154, 165] : [226, 230, 235],
      alpha: dark ? 0.07 : 0.04,
    },
    ocean: { rgb: [49, 190, 166], alpha: dark ? 0.18 : 0.14 },
    violet: { rgb: [163, 111, 231], alpha: dark ? 0.2 : 0.14 },
  };
  const dye = dyes[appearance.tint];
  return `rgba(${dye.rgb.join(", ")}, ${(dye.alpha * appearance.tintStrength).toFixed(4)})`;
}
