import {
  computed,
  nextTick,
  onBeforeUnmount,
  onMounted,
  readonly,
  ref,
  shallowRef,
  shallowReadonly,
  watch,
  type Ref,
} from "vue";
import {
  BACKGROUND_KEY,
  DEFAULT_BACKGROUND,
  MAX_IMAGE_BYTES,
  hasBackgroundFilters,
  normalizeBackground,
  type BackgroundPreferences,
  type BackgroundImageRecord,
} from "./backgroundTypes";
import { readBackgroundImage, writeBackgroundImage } from "./backgroundStorage";
import {
  disposeBackgroundRaster,
  releaseBackgroundFrame,
  runBackgroundJob,
} from "./backgroundRaster";
import { themeWallpaper, type ColorMode, type ColorThemeId } from "./themes";

function loadPreferences() {
  try {
    return normalizeBackground(
      JSON.parse(localStorage.getItem(BACKGROUND_KEY) || "null"),
    );
  } catch {
    return normalizeBackground(null);
  }
}
const preferences = ref(loadPreferences());
const custom = shallowRef<BackgroundImageRecord | null>(null);
const uploading = ref(false);
const loading = ref(true);
const processing = ref(false);
const error = ref("");
const storageNotice = ref("");
const active = ref(false);
const paintVersion = ref(0);
const paintedCanvas = shallowRef<HTMLCanvasElement | null>(null);
export const backgroundPreferences = readonly(preferences);
export const customBackground = readonly(custom);
export const backgroundUploading = readonly(uploading);
export const backgroundLoading = readonly(loading);
export const backgroundProcessing = readonly(processing);
export const backgroundError = readonly(error);
export const backgroundStorageNotice = readonly(storageNotice);
export const backgroundActive = readonly(active);
export const backgroundPaintVersion = readonly(paintVersion);
export const backgroundCanvas = shallowReadonly(paintedCanvas);
let initialization: Promise<void> | undefined;
function initializeBackground() {
  return (initialization ??= (async () => {
    try {
      custom.value = await readBackgroundImage();
      if (preferences.value.source === "custom" && !custom.value)
        error.value = "未找到已保存的图片，请重新选择；当前使用主题背景。";
    } catch {
      if (preferences.value.source === "custom")
        error.value = "无法恢复本地图片，请重新选择；当前使用主题背景。";
    } finally {
      loading.value = false;
    }
  })());
}
export function setBackground(
  update: Partial<Omit<BackgroundPreferences, "version">>,
) {
  preferences.value = normalizeBackground({ ...preferences.value, ...update });
  try {
    localStorage.setItem(BACKGROUND_KEY, JSON.stringify(preferences.value));
  } catch {
    storageNotice.value = "当前浏览器无法保存背景设置，刷新后可能恢复默认。";
  }
}
export function resetBackgroundFilters() {
  const { grayscale, blur, brightness, contrast, saturation } =
    DEFAULT_BACKGROUND;
  setBackground({ grayscale, blur, brightness, contrast, saturation });
}
export function resetBackground() {
  setBackground(DEFAULT_BACKGROUND);
  error.value = "";
}
export async function uploadBackground(file: File) {
  if (uploading.value) return;
  error.value = "";
  if (file.size <= 0 || file.size > MAX_IMAGE_BYTES) {
    error.value = "请选择不超过 20 MB 的图片。";
    return;
  }
  if (
    !["image/jpeg", "image/png", "image/webp"].includes(file.type.toLowerCase())
  ) {
    error.value = "请选择 JPG、PNG 或 WebP 图片。";
    return;
  }
  uploading.value = true;
  await initializeBackground();
  try {
    const result = await runBackgroundJob({
      kind: "prepare",
      blob: file,
      filters: DEFAULT_BACKGROUND,
    });
    if (!("blob" in result)) throw new Error("图片压缩结果无效。");
    const record: BackgroundImageRecord = {
      version: 1,
      blob: result.blob,
      name: file.name.slice(0, 160),
      width: result.width,
      height: result.height,
    };
    storageNotice.value = "";
    try {
      await writeBackgroundImage(record);
    } catch {
      storageNotice.value =
        "图片已在本次会话应用，但浏览器无法保存，刷新后需重新选择。";
    }
    custom.value = record;
    setBackground({ source: "custom" });
  } catch (cause) {
    error.value =
      cause instanceof RangeError
        ? cause.message
        : "无法处理这张图片，请确认文件有效，或换一张 JPG、PNG、WebP 图片。";
  } finally {
    uploading.value = false;
  }
}
export async function removeBackgroundImage() {
  if (uploading.value) return;
  uploading.value = true;
  try {
    await writeBackgroundImage(null);
    custom.value = null;
    setBackground({ source: "theme" });
    error.value = storageNotice.value = "";
  } catch {
    error.value = "无法删除本地保存的图片，请稍后重试。";
  } finally {
    uploading.value = false;
  }
}

/** Own one static, bounded bitmap. Filters are rasterized only after changes,
 * not during scrolling; LiquidGL can read the real canvas without URL caches.
 */
export function useBackgroundCanvas(
  canvas: Ref<HTMLCanvasElement | null>,
  theme: () => ColorThemeId,
  mode: () => ColorMode,
) {
  let disposed = false;
  let generation = 0;
  let timer: ReturnType<typeof setTimeout> | undefined;
  let abort: AbortController | undefined;
  const source = computed(() => {
    if (theme() === "mono") return null;
    if (preferences.value.source === "custom" && custom.value)
      return custom.value;
    return hasBackgroundFilters(preferences.value)
      ? themeWallpaper(theme(), mode())
      : null;
  });
  const filters = computed(() => {
    const { grayscale, blur, brightness, contrast, saturation } =
      preferences.value;
    return JSON.stringify({
      grayscale,
      blur,
      brightness,
      contrast,
      saturation,
    });
  });
  const fit = computed(() => (active.value ? preferences.value.fit : "cover"));
  const revision = computed(
    () => `${paintVersion.value}:${active.value}:${fit.value}`,
  );
  const update = async () => {
    const version = ++generation;
    clearTimeout(timer);
    abort?.abort();
    if (!canvas.value) return;
    if (!source.value) {
      active.value = processing.value = false;
      canvas.value.width = canvas.value.height = 1;
      paintVersion.value++;
      return;
    }
    const input = source.value;
    const filterValue = JSON.parse(filters.value) as BackgroundPreferences;
    processing.value = true;
    timer = setTimeout(async () => {
      const controller = new AbortController();
      abort = controller;
      try {
        let blob: Blob;
        if (typeof input === "string") {
          const response = await fetch(input, { signal: controller.signal });
          if (!response.ok) throw new Error("无法读取主题背景。");
          blob = await response.blob();
        } else blob = input.blob;
        const frame = await runBackgroundJob({
          kind: "render",
          blob,
          filters: filterValue,
        });
        if ("blob" in frame) throw new Error("背景绘制结果无效。");
        try {
          if (disposed || version !== generation || !canvas.value) return;
          const target = canvas.value;
          const context = target.getContext("2d");
          if (!context) throw new Error("无法显示背景图片。");
          target.width = frame.width;
          target.height = frame.height;
          context.drawImage(frame, 0, 0);
          paintedCanvas.value = target;
          active.value = true;
          if (preferences.value.source !== "custom" || custom.value)
            error.value = "";
          await nextTick();
          paintVersion.value++;
        } finally {
          releaseBackgroundFrame(frame);
        }
      } catch (e) {
        if (version === generation && !disposed && !controller.signal.aborted)
          error.value =
            e instanceof Error
              ? e.message
              : "背景处理失败，请恢复默认滤镜或重新选择图片。";
      } finally {
        if (version === generation && !disposed) processing.value = false;
      }
    }, 220);
  };
  const stop = watch([source, filters], update, { flush: "post" });
  onMounted(() => {
    void initializeBackground();
    void update();
  });
  onBeforeUnmount(() => {
    disposed = true;
    generation++;
    stop();
    clearTimeout(timer);
    abort?.abort();
    disposeBackgroundRaster();
    if (canvas.value) canvas.value.width = canvas.value.height = 1;
    paintedCanvas.value = null;
    active.value = processing.value = false;
  });
  return { fit, revision };
}
