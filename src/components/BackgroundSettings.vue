<script setup lang="ts">
import { nextTick, onMounted, ref, watch } from "vue";
import { vSelectionRail } from "../appearance/selectionRail";
import {
  ImagePlus,
  RotateCcw,
  Trash2,
  Image as ImageIcon,
  Check,
} from "lucide-vue-next";
import { colorTheme } from "../appearance/preferences";
import { themeWallpaper } from "../appearance/themes";
import { store } from "../store";
import {
  backgroundPreferences as preferences,
  backgroundActive,
  backgroundCanvas,
  backgroundPaintVersion,
  backgroundLoading,
  backgroundProcessing,
  backgroundUploading,
  backgroundError,
  backgroundStorageNotice,
  customBackground,
  uploadBackground,
  removeBackgroundImage,
  resetBackground,
  resetBackgroundFilters,
  setBackground,
} from "../appearance/background";
import type { BackgroundFilters } from "../appearance/backgroundTypes";
const upload = ref<HTMLInputElement | null>(null);
const preview = ref<HTMLCanvasElement | null>(null);
const ranges: {
  key: Exclude<keyof BackgroundFilters, "grayscale">;
  label: string;
  min: number;
  max: number;
  unit: string;
}[] = [
  { key: "blur", label: "背景模糊", min: 0, max: 24, unit: "px" },
  { key: "brightness", label: "背景亮度", min: 40, max: 150, unit: "%" },
  { key: "contrast", label: "背景对比度", min: 50, max: 150, unit: "%" },
  { key: "saturation", label: "背景饱和度", min: 0, max: 150, unit: "%" },
];
async function changed(event: Event) {
  const input = event.target as HTMLInputElement;
  const file = input.files?.[0];
  if (file) await uploadBackground(file);
  input.value = "";
}
function paintPreview() {
  const source = backgroundCanvas.value;
  const target = preview.value;
  if (!source || !target || !backgroundActive.value) return;
  target.width = 640;
  target.height = 360;
  const context = target.getContext("2d");
  if (!context) return;
  context.clearRect(0, 0, 640, 360);
  const ratio =
    preferences.value.fit === "contain"
      ? Math.min(640 / source.width, 360 / source.height)
      : Math.max(640 / source.width, 360 / source.height);
  const width = source.width * ratio,
    height = source.height * ratio;
  context.drawImage(
    source,
    (640 - width) / 2,
    (360 - height) / 2,
    width,
    height,
  );
}
watch(
  [backgroundPaintVersion, () => preferences.value.fit],
  () => void nextTick(paintPreview),
  { flush: "post" },
);
onMounted(paintPreview);
</script>
<template>
  <section
    class="glass settings-panel background-settings-panel"
    aria-labelledby="background-settings-title"
  >
    <div class="section-heading background-heading" data-motion-reveal>
      <div>
        <span class="background-eyebrow"
          ><ImageIcon :size="14" /> BACKGROUND</span
        >
        <h2 id="background-settings-title">换一幅喜欢的背景</h2>
        <p class="small muted">
          主题负责界面配色，背景图片与滤镜可以单独选择。
        </p>
      </div>
      <button
        class="text-button"
        :disabled="backgroundUploading"
        @click="resetBackground"
      >
        <RotateCcw :size="15" />恢复默认背景
      </button>
    </div>
    <div class="background-layout">
      <div class="background-image-side">
        <div
          class="background-preview"
          role="img"
          aria-label="当前背景预览"
          data-liquid-ignore
        >
          <canvas v-show="backgroundActive" ref="preview" />
          <img
            v-if="!backgroundActive"
            :src="themeWallpaper(colorTheme, store.theme)"
            alt=""
          />
          <span
            class="background-preview-label"
            :data-motion-key="preferences.source"
            ><Check :size="12" />{{
              backgroundProcessing ? "正在处理…" : "当前显示"
            }}</span
          >
        </div>
        <div
          class="background-source-options"
          v-selection-rail="{
            value: preferences.source,
            selector: 'button.selected',
          }"
          role="group"
          aria-label="背景来源"
        >
          <button
            :aria-pressed="preferences.source === 'theme'"
            :class="{ selected: preferences.source === 'theme' }"
            :disabled="backgroundUploading"
            @click="setBackground({ source: 'theme' })"
          >
            主题背景
          </button>
          <button
            :aria-pressed="preferences.source === 'custom'"
            :class="{ selected: preferences.source === 'custom' }"
            :disabled="!customBackground || backgroundUploading"
            @click="setBackground({ source: 'custom' })"
          >
            自定义图片
          </button>
        </div>
        <input
          ref="upload"
          class="background-file-input"
          type="file"
          accept="image/jpeg,image/png,image/webp"
          aria-label="选择背景图片"
          :disabled="backgroundUploading || backgroundLoading"
          @change="changed"
        />
        <div class="button-row background-upload-actions">
          <button
            class="button secondary"
            :disabled="backgroundUploading || backgroundLoading"
            @click="upload?.click()"
          >
            <ImagePlus :size="17" />{{
              backgroundUploading
                ? "正在处理图片…"
                : customBackground
                  ? "替换背景图片"
                  : "上传本地图片"
            }}
          </button>
          <button
            v-if="customBackground"
            class="icon-button"
            aria-label="删除背景图片"
            title="删除背景图片"
            :disabled="backgroundUploading"
            @click="removeBackgroundImage"
          >
            <Trash2 :size="18" />
          </button>
        </div>
        <p v-if="customBackground" class="background-file-meta">
          <strong>{{ customBackground.name }}</strong
          ><span
            >{{ customBackground.width }} × {{ customBackground.height }} ·
            {{ Math.max(1, Math.round(customBackground.blob.size / 1024)) }}
            KB</span
          >
        </p>
        <p class="small muted background-help">
          支持 JPG、PNG、WebP，最大 20
          MB。图片会自动缩放压缩，仅保存在当前浏览器，不会上传到服务器。
        </p>
      </div>
      <div class="background-filter-side">
        <div class="background-filter-heading" data-motion-reveal>
          <h3>背景滤镜</h3>
          <button class="text-button" @click="resetBackgroundFilters">
            <RotateCcw :size="14" />重置滤镜
          </button>
        </div>
        <label class="background-grayscale"
          ><span
            ><strong>黑白背景</strong
            ><small>只改变背景，保留界面与图表的主题颜色</small></span
          ><input
            type="checkbox"
            :checked="preferences.grayscale"
            @change="
              setBackground({
                grayscale: ($event.target as HTMLInputElement).checked,
              })
            "
        /></label>
        <label
          v-for="range in ranges"
          :key="range.key"
          class="background-range"
        >
          <span
            >{{ range.label
            }}<output
              >{{ preferences[range.key] }}{{ range.unit }}</output
            ></span
          >
          <input
            type="range"
            :aria-label="range.label"
            :min="range.min"
            :max="range.max"
            step="1"
            :value="preferences[range.key]"
            :disabled="range.key === 'saturation' && preferences.grayscale"
            @input="
              setBackground({
                [range.key]: Number(($event.target as HTMLInputElement).value),
              })
            "
          />
        </label>
        <label class="background-fit"
          >图片适配<select
            aria-label="背景图片适配"
            :value="preferences.fit"
            @change="
              setBackground({
                fit: ($event.target as HTMLSelectElement).value as
                  | 'cover'
                  | 'contain',
              })
            "
          >
            <option value="cover">铺满屏幕</option>
            <option value="contain">完整显示</option>
          </select></label
        >
        <p class="small muted background-help">
          滤镜也可用于主题背景。调节后自动应用，浅深模式共用背景设置。
        </p>
      </div>
    </div>
    <p v-if="colorTheme === 'mono'" class="notice">
      纯白 / 纯黑主题保持纯色背景；图片和滤镜设置已保留，切回彩色主题后恢复。
    </p>
    <p v-if="backgroundError" class="notice error" role="alert">
      {{ backgroundError }}
    </p>
    <p v-if="backgroundStorageNotice" class="notice warning" role="status">
      {{ backgroundStorageNotice }}
    </p>
  </section>
</template>
<style scoped>
.background-settings-panel {
  grid-column: 1 / -1;
  min-width: 0;
}
.background-settings-panel button {
  min-height: 44px;
}
.background-heading {
  flex-wrap: wrap;
  gap: 14px;
  margin-bottom: 24px;
}
.background-heading h2 {
  margin: 7px 0;
}
.background-eyebrow {
  display: flex;
  align-items: center;
  gap: 7px;
  color: var(--green);
  font-size: calc(10px * var(--ui-text-scale, 1));
  font-weight: 650;
  letter-spacing: 0.13em;
}
.background-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
  gap: 30px;
}
.background-image-side,
.background-filter-side {
  min-width: 0;
}
.background-preview {
  position: relative;
  aspect-ratio: 16 / 9;
  overflow: hidden;
  border-radius: 18px;
  border: 1px solid var(--line);
  background: var(--bg);
}
.background-preview img,
.background-preview canvas {
  width: 100%;
  height: 100%;
  display: block;
  object-fit: cover;
}
.background-preview-label {
  position: absolute;
  bottom: 12px;
  left: 12px;
  display: inline-flex;
  align-items: center;
  gap: 5px;
  background: var(--surface-solid);
  color: var(--text);
  border: 1px solid var(--line);
  border-radius: 100px;
  padding: 6px 10px;
  font-size: calc(10px * var(--ui-text-scale, 1));
}
.background-source-options {
  display: flex;
  gap: 8px;
  margin: 15px 0;
}
.background-source-options button {
  flex: 1;
  min-height: 44px;
  border-radius: 12px;
  border: 1px solid var(--line);
  background: var(--surface-soft);
  color: var(--muted);
  font-size: calc(12px * var(--ui-text-scale, 1));
}
.background-source-options button.selected {
  color: var(--green);
  background: var(--green-soft);
  border-color: var(--green);
}
.background-file-input {
  display: none;
}
.background-upload-actions {
  flex-wrap: wrap;
}
.background-file-meta {
  margin-top: 14px;
  display: flex;
  flex-direction: column;
  gap: 5px;
  font-size: calc(12px * var(--ui-text-scale, 1));
  overflow-wrap: anywhere;
}
.background-file-meta span {
  color: var(--muted);
  font-size: calc(11px * var(--ui-text-scale, 1));
}
.background-help {
  line-height: 1.8;
  margin-top: 14px;
}
.background-filter-heading {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  margin-bottom: 10px;
}
.background-grayscale {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 15px;
  padding: 14px 0 18px;
  border-bottom: 1px solid var(--line);
}
.background-grayscale strong {
  display: block;
  font-size: calc(13px * var(--ui-text-scale, 1));
}
.background-grayscale small {
  display: block;
  font-size: calc(11px * var(--ui-text-scale, 1));
  color: var(--muted);
  line-height: 1.7;
  margin-top: 5px;
}
.background-grayscale input {
  width: 24px;
  height: 24px;
  flex-shrink: 0;
  accent-color: var(--green);
}
.background-range {
  display: block;
  margin: 16px 0;
}
.background-range > span {
  display: flex;
  justify-content: space-between;
  gap: 10px;
  color: var(--muted);
  font-size: calc(12px * var(--ui-text-scale, 1));
}
.background-range output {
  color: var(--text);
  font-variant-numeric: tabular-nums;
}
.background-range input {
  display: block;
  width: 100%;
  min-height: 44px;
  padding: 0;
  accent-color: var(--green);
  cursor: pointer;
}
.background-fit {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 12px;
  color: var(--muted);
  font-size: calc(12px * var(--ui-text-scale, 1));
}
.background-fit select {
  width: auto;
  min-width: 160px;
  max-width: 100%;
  min-height: 44px;
}
@media (max-width: 760px) {
  .background-layout {
    grid-template-columns: 1fr;
    gap: 24px;
  }
}
</style>
