export interface BackgroundFilters {
  grayscale: boolean;
  blur: number;
  brightness: number;
  contrast: number;
  saturation: number;
}
export interface BackgroundPreferences extends BackgroundFilters {
  version: 1;
  source: "theme" | "custom";
  fit: "cover" | "contain";
}
export const BACKGROUND_KEY = "edgesense-background-v1";
export const MAX_IMAGE_BYTES = 20 * 1024 * 1024;
export const MAX_BACKGROUND_PIXELS = 2_073_600;
export const MAX_BACKGROUND_SIDE = 1920;
export const DEFAULT_BACKGROUND: Readonly<BackgroundPreferences> =
  Object.freeze({
    version: 1,
    source: "theme",
    fit: "cover",
    grayscale: false,
    blur: 0,
    brightness: 100,
    contrast: 100,
    saturation: 100,
  });
export function normalizeBackground(value: unknown): BackgroundPreferences {
  const input =
    value && typeof value === "object"
      ? (value as Record<string, unknown>)
      : {};
  const number = (key: keyof BackgroundFilters, min: number, max: number) => {
    const value = input[key];
    return typeof value === "number" && Number.isFinite(value)
      ? Math.round(Math.min(max, Math.max(min, value)))
      : (DEFAULT_BACKGROUND[key] as number);
  };
  return {
    version: 1,
    source: input.source === "custom" ? "custom" : "theme",
    fit: input.fit === "contain" ? "contain" : "cover",
    grayscale: input.grayscale === true,
    blur: number("blur", 0, 24),
    brightness: number("brightness", 40, 150),
    contrast: number("contrast", 50, 150),
    saturation: number("saturation", 0, 150),
  };
}
export function hasBackgroundFilters(value: BackgroundFilters) {
  return (
    value.grayscale ||
    value.blur !== 0 ||
    value.brightness !== 100 ||
    value.contrast !== 100 ||
    value.saturation !== 100
  );
}
export function backgroundFilter(value: BackgroundFilters) {
  return `grayscale(${value.grayscale ? 1 : 0}) saturate(${value.saturation / 100}) brightness(${value.brightness / 100}) contrast(${value.contrast / 100}) blur(${value.blur}px)`;
}
export function backgroundSize(width: number, height: number) {
  if (
    !Number.isFinite(width) ||
    !Number.isFinite(height) ||
    width < 1 ||
    height < 1 ||
    width * height > 48_000_000
  )
    throw new RangeError("图片尺寸无效或超过 4800 万像素，请先缩小图片。");
  const ratio = Math.min(
    1,
    MAX_BACKGROUND_SIDE / Math.max(width, height),
    Math.sqrt(MAX_BACKGROUND_PIXELS / (width * height)),
  );
  return {
    width: Math.max(1, Math.floor(width * ratio)),
    height: Math.max(1, Math.floor(height * ratio)),
  };
}
export interface BackgroundImageRecord {
  version: 1;
  blob: Blob;
  name: string;
  width: number;
  height: number;
}
export interface BackgroundJob {
  kind: "prepare" | "render";
  blob: Blob;
  filters: BackgroundFilters;
}
export interface PreparedBackground {
  blob: Blob;
  width: number;
  height: number;
}
