import { computed, readonly, ref, watch } from "vue";
import {
  ICON_KEY,
  iconFit,
  normalizeIcon,
  type IconPreset,
} from "./iconPresets";
function load() {
  try {
    return normalizeIcon(JSON.parse(localStorage.getItem(ICON_KEY) || "null"));
  } catch {
    return normalizeIcon(null);
  }
}
const preferences = ref(load());
export const iconPreferences = readonly(preferences);
export const iconNotice = ref("");
export const iconUploading = ref(false);
export const iconUrl = computed(() =>
  preferences.value.preset === "custom" && preferences.value.custom
    ? preferences.value.custom.data
    : `/icons/${preferences.value.preset}.svg`,
);
let revision = 0;
function save() {
  iconNotice.value = "";
  try {
    localStorage.setItem(ICON_KEY, JSON.stringify(preferences.value));
  } catch {
    iconNotice.value =
      "图标本次会话已生效，浏览器未能保存，刷新后可能需要重新选择。";
  }
}
function apply() {
  const link = document.querySelector<HTMLLinkElement>('link[rel="icon"]');
  if (link) {
    link.type =
      preferences.value.preset === "custom" ? "image/png" : "image/svg+xml";
    link.href = iconUrl.value;
  }
}
export function setIcon(preset: IconPreset | "custom") {
  revision++;
  if (preset === "custom" && !preferences.value.custom) return;
  preferences.value.preset = preset;
  save();
}
export function removeCustomIcon() {
  revision++;
  if (preferences.value.preset === "custom") preferences.value.preset = "pulse";
  preferences.value.custom = null;
  save();
}
export async function uploadIcon(file: File) {
  const current = ++revision;
  if (!["image/png", "image/jpeg", "image/webp"].includes(file.type))
    throw new Error("请选择 PNG、JPG 或 WebP 图片。");
  if (!file.size || file.size > 5 * 1024 * 1024)
    throw new Error("请选择不超过 5 MB 的图片。");
  iconUploading.value = true;
  const url = URL.createObjectURL(file),
    image = new Image();
  try {
    image.src = url;
    await image.decode();
    const size = iconFit(image.naturalWidth, image.naturalHeight);
    const canvas = document.createElement("canvas");
    canvas.width = canvas.height = 256;
    const context = canvas.getContext("2d");
    if (!context) throw new Error("无法处理图标图片。");
    context.imageSmoothingQuality = "high";
    context.drawImage(
      image,
      (256 - size.width) / 2,
      (256 - size.height) / 2,
      size.width,
      size.height,
    );
    const data = canvas.toDataURL("image/png");
    canvas.width = canvas.height = 1;
    if (data.length >= 400_000)
      throw new Error("图标处理失败，请尝试其他图片。");
    if (current !== revision) return;
    preferences.value = {
      preset: "custom",
      custom: { data, name: file.name.slice(0, 180) },
    };
    save();
  } finally {
    URL.revokeObjectURL(url);
    image.src = "";
    iconUploading.value = false;
  }
}
export function resetInvalidIcon() {
  if (preferences.value.preset !== "custom") return;
  preferences.value.preset = "pulse";
  preferences.value.custom = null;
  save();
  iconNotice.value = "已保存的图片无法读取，已恢复默认图标。";
}
watch(iconUrl, apply, { immediate: true, flush: "sync" });
