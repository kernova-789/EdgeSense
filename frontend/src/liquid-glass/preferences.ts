import { computed, onMounted, onUnmounted, readonly, ref } from "vue";
import {
  DEFAULT_GLASS_APPEARANCE,
  clampTransparency,
  normalizeGlassAppearance,
  type GlassAppearance,
  type GlassTint,
} from "./appearance";

export type GlassPreference = "auto" | "edge" | "reduced";
const STORAGE_KEY = "edgesense-glass-quality";
export const APPEARANCE_STORAGE_KEY = "edgesense-glass-appearance-v2";
const LEGACY_APPEARANCE_STORAGE_KEY = "edgesense-glass-appearance-v1";

function initialPreference(): GlassPreference | undefined {
  try {
    const saved = localStorage.getItem(STORAGE_KEY);
    if (saved === "auto" || saved === "edge" || saved === "reduced") return saved;
  } catch {
    // No saved choice when browser storage is unavailable.
  }
}

const panel = typeof matchMedia === "function" ? matchMedia("(max-width: 1300px), (pointer: coarse)") : null;
const preferEdge = ref(!!panel?.matches);
const preference = ref(initialPreference());
export const glassPreference = computed(() => preference.value ?? (preferEdge.value ? "edge" : "auto"));

export function useGlassViewport() {
  const sync = () => { preferEdge.value = !!panel?.matches; };
  onMounted(() => panel?.addEventListener("change", sync));
  onUnmounted(() => panel?.removeEventListener("change", sync));
}

function initialAppearance(): GlassAppearance {
  try {
    const raw =
      localStorage.getItem(APPEARANCE_STORAGE_KEY) ??
      localStorage.getItem(LEGACY_APPEARANCE_STORAGE_KEY);
    return normalizeGlassAppearance(JSON.parse(raw ?? "null"));
  } catch {
    return { ...DEFAULT_GLASS_APPEARANCE };
  }
}

const appearance = ref<GlassAppearance>(initialAppearance());
export const glassAppearance = readonly(appearance);

function persist(next: GlassAppearance) {
  try {
    localStorage.setItem(APPEARANCE_STORAGE_KEY, JSON.stringify(next));
  } catch {
    // Controls remain usable when storage is unavailable.
  }
}

export function setGlassAppearance(value: Partial<GlassAppearance>) {
  appearance.value = normalizeGlassAppearance({
    ...appearance.value,
    ...value,
  });
  persist(appearance.value);
}

/** Smoothly adjust glass transmittance (0 = thick frosted, 100 = ultra crystal clear). */
export function setGlassTransparency(transparency: number) {
  setGlassAppearance({
    transparency: clampTransparency(transparency),
  });
}

export function setGlassTint(tint: GlassTint) {
  setGlassAppearance({ tint });
}

export function resetGlassAppearance() {
  appearance.value = { ...DEFAULT_GLASS_APPEARANCE };
  persist(appearance.value);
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
