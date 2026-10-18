import { readonly, ref } from "vue";
import {
  DEFAULT_GLASS_APPEARANCE,
  normalizeGlassAppearance,
  type GlassAppearance,
} from "./appearance";

export type GlassPreference = "auto" | "reduced";
const STORAGE_KEY = "edgesense-glass-quality";
export const APPEARANCE_STORAGE_KEY = "edgesense-glass-appearance-v1";

function initialPreference(): GlassPreference {
  try {
    return localStorage.getItem(STORAGE_KEY) === "reduced" ? "reduced" : "auto";
  } catch {
    return "auto";
  }
}

const preference = ref<GlassPreference>(initialPreference());
export const glassPreference = readonly(preference);

function initialAppearance() {
  try {
    return normalizeGlassAppearance(
      JSON.parse(localStorage.getItem(APPEARANCE_STORAGE_KEY) ?? "null"),
    );
  } catch {
    return { ...DEFAULT_GLASS_APPEARANCE };
  }
}

const appearance = ref<GlassAppearance>(initialAppearance());
export const glassAppearance = readonly(appearance);

export function setGlassAppearance(value: Partial<GlassAppearance>) {
  appearance.value = normalizeGlassAppearance({
    ...appearance.value,
    ...value,
  });
  try {
    localStorage.setItem(
      APPEARANCE_STORAGE_KEY,
      JSON.stringify(appearance.value),
    );
  } catch {
    // Controls remain usable when storage is unavailable.
  }
}

export function resetGlassAppearance() {
  setGlassAppearance({ ...DEFAULT_GLASS_APPEARANCE });
}

/** Manual fallback for touch panels or GPUs where a simpler surface is preferred. */
export function setGlassPreference(value: GlassPreference) {
  preference.value = value;
  try {
    localStorage.setItem(STORAGE_KEY, value);
  } catch {
    // The current session still honours the setting in storage-restricted browsers.
  }
}
