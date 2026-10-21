export type ColorThemeId =
  | "lagoon"
  | "aurora"
  | "iris"
  | "forest"
  | "amber"
  | "graphite"
  | "one-dark-pro"
  | "mono";
export type ColorMode = "light" | "dark";

export interface ThemeColors {
  background: string;
  solid: string;
  soft: string;
  text: string;
  muted: string;
  faint: string;
  accent: string;
  strong: string;
  accentSoft: string;
  glass: string;
  /** Optional channel colors, independent of the interface's accent color. */
  signalColors?: readonly [string, string, string];
}
export interface ColorTheme {
  id: ColorThemeId;
  name: string;
  description: string;
  swatches: string[];
  light: ThemeColors;
  dark: ThemeColors;
}

export const THEMES: ColorTheme[] = [
  {
    id: "lagoon",
    name: "海盐清透",
    description: "青绿与雾蓝，安静而通透",
    swatches: ["#82c8c3", "#dae8ee", "#c7c4e8"],
    light: {
      background: "#e7edf3",
      solid: "#f8fafc",
      soft: "#edf2f5",
      text: "#203542",
      muted: "#647985",
      faint: "#7d929d",
      accent: "#287f85",
      strong: "#206a73",
      accentSoft: "#deeeed",
      glass: "#e4f1f6",
    },
    dark: {
      background: "#121f2d",
      solid: "#1b2c3c",
      soft: "#263b4d",
      text: "#e5eef6",
      muted: "#a0b4c4",
      faint: "#7f98aa",
      accent: "#82c8c3",
      strong: "#a3dbd6",
      accentSoft: "#23454b",
      glass: "#183042",
    },
  },
  {
    id: "aurora",
    name: "极光蓝",
    description: "冰蓝光感，清晰而沉稳",
    swatches: ["#719fea", "#dce8fc", "#aabbed"],
    light: {
      background: "#e6edf8",
      solid: "#f7faff",
      soft: "#eaf0fa",
      text: "#233953",
      muted: "#627994",
      faint: "#7b91ac",
      accent: "#3568b5",
      strong: "#275591",
      accentSoft: "#dfeafa",
      glass: "#c4dcfa",
    },
    dark: {
      background: "#111c30",
      solid: "#1b2b46",
      soft: "#283c59",
      text: "#e4edfc",
      muted: "#a4b7d2",
      faint: "#8098b8",
      accent: "#92b7f6",
      strong: "#b9d3ff",
      accentSoft: "#263e64",
      glass: "#244574",
    },
  },
  {
    id: "iris",
    name: "鸢尾紫",
    description: "柔紫与月白，细腻有层次",
    swatches: ["#ab8dd9", "#eee7f8", "#c4a6d5"],
    light: {
      background: "#ece7f4",
      solid: "#fcf9ff",
      soft: "#f0ebf7",
      text: "#3a3050",
      muted: "#7c6c90",
      faint: "#9a8aa9",
      accent: "#7851a5",
      strong: "#62418b",
      accentSoft: "#ece2f6",
      glass: "#e3cffa",
    },
    dark: {
      background: "#20192e",
      solid: "#30263f",
      soft: "#41334f",
      text: "#f0e8fb",
      muted: "#bfb0d0",
      faint: "#a08db5",
      accent: "#c9a7ee",
      strong: "#e0c5ff",
      accentSoft: "#49355e",
      glass: "#554072",
    },
  },
  {
    id: "forest",
    name: "森林绿",
    description: "苔绿与晨雾，自然而舒展",
    swatches: ["#7fb895", "#e0ecdc", "#b7c9a2"],
    light: {
      background: "#e6eee5",
      solid: "#f8fcf6",
      soft: "#eaf2e7",
      text: "#2d4234",
      muted: "#697f6f",
      faint: "#8a9f8a",
      accent: "#417c56",
      strong: "#326344",
      accentSoft: "#dfeddd",
      glass: "#d3ead1",
    },
    dark: {
      background: "#17251d",
      solid: "#22382b",
      soft: "#2e4836",
      text: "#e7f3e5",
      muted: "#adc4ae",
      faint: "#87a58c",
      accent: "#a1d3a8",
      strong: "#c1e6bf",
      accentSoft: "#31533a",
      glass: "#345b3f",
    },
  },
  {
    id: "amber",
    name: "琥珀金",
    description: "暖金与奶油白，温润明亮",
    swatches: ["#c9a56f", "#f3e8d6", "#dfbc9b"],
    light: {
      background: "#f1eade",
      solid: "#fffcf6",
      soft: "#f5eee2",
      text: "#493b2a",
      muted: "#85745d",
      faint: "#a38f74",
      accent: "#95631f",
      strong: "#78501a",
      accentSoft: "#f3e6ce",
      glass: "#f0dbb3",
    },
    dark: {
      background: "#292118",
      solid: "#3b3022",
      soft: "#4c3d2b",
      text: "#f7eddc",
      muted: "#cbbb9f",
      faint: "#aa9475",
      accent: "#e3be80",
      strong: "#f2d6a5",
      accentSoft: "#58432a",
      glass: "#705132",
    },
  },
  {
    id: "graphite",
    name: "石墨灰",
    description: "银灰与炭黑，专注于内容",
    swatches: ["#929ba6", "#e4e7eb", "#b6bec7"],
    light: {
      background: "#e8eaee",
      solid: "#fbfcfe",
      soft: "#eef0f3",
      text: "#303740",
      muted: "#717b88",
      faint: "#929aa5",
      accent: "#576779",
      strong: "#455363",
      accentSoft: "#e1e6ec",
      glass: "#e0e4ea",
    },
    dark: {
      background: "#1b1f25",
      solid: "#2a3039",
      soft: "#383f49",
      text: "#edf0f4",
      muted: "#b7bec8",
      faint: "#949eac",
      accent: "#b5c2d2",
      strong: "#d5dfea",
      accentSoft: "#414c5b",
      glass: "#465262",
    },
  },
  {
    id: "one-dark-pro",
    name: "炭夜蓝紫",
    description: "配色参考 One Dark Pro，独立适配",
    swatches: ["#282c34", "#61afef", "#c678dd"],
    light: {
      background: "#eef0f4",
      solid: "#fafbfc",
      soft: "#e7eaf0",
      text: "#383a42",
      muted: "#606875",
      faint: "#757d8b",
      accent: "#2866a8",
      strong: "#205389",
      accentSoft: "#dfeaf7",
      glass: "#d8dfe9",
      signalColors: ["#4b7230", "#2866a8", "#9151ac"],
    },
    dark: {
      background: "#282c34",
      solid: "#2c313c",
      soft: "#323842",
      text: "#d7dae0",
      muted: "#abb2bf",
      faint: "#9199a8",
      accent: "#61afef",
      strong: "#86c6ff",
      accentSoft: "#283e52",
      glass: "#21252b",
      signalColors: ["#98c379", "#61afef", "#c678dd"],
    },
  },
  {
    id: "mono",
    name: "纯白 / 纯黑",
    description: "纯色背景与实心面板，专注清晰阅读",
    swatches: ["#ffffff", "#888888", "#000000"],
    light: {
      background: "#ffffff",
      solid: "#ffffff",
      soft: "#f1f1f1",
      text: "#000000",
      muted: "#555555",
      faint: "#666666",
      accent: "#000000",
      strong: "#000000",
      accentSoft: "#e9e9e9",
      glass: "#ffffff",
    },
    dark: {
      background: "#000000",
      solid: "#000000",
      soft: "#191919",
      text: "#ffffff",
      muted: "#bdbdbd",
      faint: "#999999",
      accent: "#ffffff",
      strong: "#ffffff",
      accentSoft: "#292929",
      glass: "#000000",
    },
  },
];

export function normalizeColorTheme(value: unknown): ColorThemeId {
  return THEMES.find((theme) => theme.id === value)?.id ?? "lagoon";
}
export function getColorTheme(id: ColorThemeId) {
  return THEMES.find((theme) => theme.id === id)!;
}
export function rgb(hex: string) {
  return [1, 3, 5].map((start) => parseInt(hex.slice(start, start + 2), 16));
}
export function rgba(hex: string, alpha: number) {
  return `rgba(${rgb(hex).join(", ")}, ${Math.min(1, Math.max(0, alpha)).toFixed(4)})`;
}
export function themeWallpaper(id: ColorThemeId, mode: ColorMode) {
  return id === "lagoon"
    ? `/wallpaper-${mode}.svg`
    : `/themes/${id}-${mode}.svg`;
}

/** Lagoon retains the original glass; named glass dyes override a theme. */
export function themeGlassTint(
  id: ColorThemeId,
  mode: ColorMode,
  strength: number,
  fallback = false,
) {
  if (id === "lagoon") return undefined;
  const colors = getColorTheme(id)[mode];
  return rgba(
    fallback ? colors.solid : colors.glass,
    Math.min(
      0.95,
      (fallback ? (mode === "dark" ? 0.74 : 0.64) : 0.24) * strength,
    ),
  );
}
export function themeGlassOverlay(
  id: ColorThemeId,
  mode: ColorMode,
  strength: number,
) {
  if (id === "lagoon") return undefined;
  return rgba(
    getColorTheme(id)[mode].accent,
    (mode === "dark" ? 0.09 : 0.06) * strength,
  );
}
