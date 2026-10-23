import { computed, readonly, ref } from "vue";
import { rgb, rgba, type ThemeColors } from "./themes";
import { contrastRatio } from "./contrast";

export interface ReadabilityPreferences {
  version: 1;
  fontScale: number;
  boldText: boolean;
  highContrast: boolean;
  relaxedSpacing: boolean;
  opaqueSurfaces: boolean;
}
export const READABILITY_KEY = "edgesense-readability-v1";
export const DEFAULT_READABILITY: Readonly<ReadabilityPreferences> =
  Object.freeze({
    version: 1,
    fontScale: 1,
    boldText: false,
    highContrast: false,
    relaxedSpacing: false,
    opaqueSurfaces: false,
  });

export function normalizeReadability(value: unknown): ReadabilityPreferences {
  const input =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {};
  const scale =
    typeof input.fontScale === "number" && Number.isFinite(input.fontScale)
      ? Math.round(Math.min(1.5, Math.max(1, input.fontScale)) * 10) / 10
      : 1;
  return {
    version: 1,
    fontScale: scale,
    boldText: input.boldText === true,
    highContrast: input.highContrast === true,
    relaxedSpacing: input.relaxedSpacing === true,
    opaqueSurfaces: input.opaqueSurfaces === true,
  };
}
function loadPreferences() {
  try {
    return normalizeReadability(
      JSON.parse(localStorage.getItem(READABILITY_KEY) || "null"),
    );
  } catch {
    return normalizeReadability(null);
  }
}
const preferences = ref(loadPreferences());
const mono = ref(false);
let baseColors: ThemeColors | undefined;
let darkMode = false;
export const readabilityPreferences = readonly(preferences);
export const themeRequiresOpaque = readonly(mono);
export const effectiveOpaqueSurfaces = computed(
  () => mono.value || preferences.value.opaqueSurfaces,
);

// Mix toward the palette's main text, keeping secondary copy distinct but clear.
export function readabilityColors(
  colors: ThemeColors,
  enhanced: boolean,
  dark: boolean,
) {
  const mix = (amount: number) => {
    const foreground = rgb(colors.text);
    const background = rgb(colors.solid);
    return `#${foreground
      .map((channel, i) =>
        Math.round(channel * amount + background[i]! * (1 - amount))
          .toString(16)
          .padStart(2, "0"),
      )
      .join("")}`;
  };
  const readableMix = (initial: number) => {
    let amount = initial,
      color = mix(amount);
    while (
      amount < 1 &&
      Math.min(
        contrastRatio(color, colors.solid),
        contrastRatio(color, colors.soft),
      ) < 4.5
    ) {
      amount = Math.min(1, amount + 0.02);
      color = mix(amount);
    }
    return color;
  };
  return {
    "--muted": enhanced ? readableMix(0.85) : colors.muted,
    "--faint": enhanced ? readableMix(0.76) : colors.faint,
    "--line": rgba(colors.text, enhanced ? 0.36 : dark ? 0.12 : 0.1),
  };
}
function apply() {
  if (typeof document === "undefined") return;
  const root = document.documentElement;
  const value = preferences.value;
  root.style.setProperty("--ui-text-scale", String(value.fontScale));
  root.dataset.textSize = value.fontScale >= 1.3 ? "large" : "standard";
  root.dataset.textWeight = value.boldText ? "bold" : "normal";
  root.dataset.textContrast = value.highContrast ? "high" : "normal";
  root.dataset.textSpacing = value.relaxedSpacing ? "relaxed" : "standard";
  root.dataset.uiSurfaces = effectiveOpaqueSurfaces.value ? "solid" : "glass";
  if (baseColors) {
    for (const [key, color] of Object.entries(
      readabilityColors(baseColors, value.highContrast, darkMode),
    ))
      root.style.setProperty(key, color);
  }
}
export function applyReadabilityTheme(
  colors: ThemeColors,
  isMono: boolean,
  dark: boolean,
) {
  baseColors = colors;
  darkMode = dark;
  mono.value = isMono;
  apply();
}
export function setReadability(
  update: Partial<Omit<ReadabilityPreferences, "version">>,
) {
  preferences.value = normalizeReadability({ ...preferences.value, ...update });
  try {
    localStorage.setItem(READABILITY_KEY, JSON.stringify(preferences.value));
  } catch {
    /* Preferences still apply for this session. */
  }
  apply();
}
export function resetReadability() {
  setReadability(DEFAULT_READABILITY);
}
apply();
