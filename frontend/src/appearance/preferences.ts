import { readonly, ref } from "vue";
import { applyReadabilityTheme } from "./readability";
import { primaryButtonInk } from "./contrast";
import {
  getColorTheme,
  normalizeColorTheme,
  rgba,
  type ColorMode,
  type ColorThemeId,
} from "./themes";

export type MotionPreference = "full" | "reduced";
const COLOR_KEY = "edgesense-color-theme";
const MOTION_KEY = "edgesense-motion";
function stored(key: string) {
  try {
    return localStorage.getItem(key);
  } catch {
    return null;
  }
}
const palette = ref<ColorThemeId>(normalizeColorTheme(stored(COLOR_KEY)));
const motion = ref<MotionPreference>(
  stored(MOTION_KEY) === "reduced" ? "reduced" : "full",
);
export const colorTheme = readonly(palette);
export const motionPreference = readonly(motion);
function save(key: string, value: string) {
  try {
    localStorage.setItem(key, value);
  } catch {
    /* Session settings still work. */
  }
}

export function applyColorTheme(mode: ColorMode) {
  const theme = getColorTheme(palette.value);
  const colors = theme[mode];
  const dark = mode === "dark";
  const values: Record<string, string> = {
    "--bg": colors.background,
    "--surface": rgba(
      colors.solid,
      theme.composition === "balanced" ? 0.96 : dark ? 0.82 : 0.72,
    ),
    "--surface-solid": colors.solid,
    "--surface-soft": colors.soft,
    "--text": colors.text,
    "--muted": colors.muted,
    "--faint": colors.faint,
    "--line": rgba(colors.text, dark ? 0.12 : 0.1),
    "--green": colors.accent,
    "--green-dark": colors.strong,
    "--green-soft": colors.accentSoft,
    "--chart":
      palette.value === "lagoon"
        ? dark
          ? "#80c8c3"
          : "#4a9d9e"
        : colors.accent,
    "--signal-1": colors.signalColors?.[0] ?? "var(--green)",
    "--signal-2": colors.signalColors?.[1] ?? "var(--blue)",
    "--signal-3": colors.signalColors?.[2] ?? "var(--amber)",
    "--theme-brand-start": colors.accent,
    "--theme-brand-end": colors.strong,
    "--theme-primary-ink": primaryButtonInk(colors, mode),
    "--theme-hero-from": rgba(colors.accent, dark ? 0.17 : 0.12),
    "--theme-hero-to": rgba(colors.glass, dark ? 0.08 : 0.28),
    "--theme-preview-from": colors.accentSoft,
    "--theme-preview-to": colors.glass,
    "--theme-accent-glow": rgba(colors.accent, 0.15),
    "--story-secondary": colors.illustrationAccent ?? colors.accent,
    "--status-normal": dark ? "#82c8c3" : "#287f85",
    "--status-normal-soft": dark ? "#23454b" : "#deeeed",
  };
  document.documentElement.dataset.colorTheme = palette.value;
  document.documentElement.dataset.themeComposition =
    theme.composition ?? "glass";
  for (const [key, value] of Object.entries(values))
    document.documentElement.style.setProperty(key, value);
  applyReadabilityTheme(colors, palette.value === "mono", dark);
}
export function setColorTheme(id: ColorThemeId) {
  palette.value = normalizeColorTheme(id);
  save(COLOR_KEY, palette.value);
  const mode =
    document.documentElement.dataset.theme === "dark" ? "dark" : "light";
  applyColorTheme(mode);
}
export function setMotionPreference(value: MotionPreference) {
  motion.value = value === "reduced" ? "reduced" : "full";
  save(MOTION_KEY, motion.value);
  document.documentElement.dataset.motion =
    motion.value === "reduced" ||
    matchMedia("(prefers-reduced-motion: reduce)").matches
      ? "reduced"
      : "full";
}
