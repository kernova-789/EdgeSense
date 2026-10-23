<script setup lang="ts">
import { ref } from "vue";
import { Check, ImagePlus, RotateCcw, Trash2 } from "lucide-vue-next";
import { ICON_PRESETS } from "../appearance/iconPresets";
import {
  iconPreferences,
  iconUrl,
  iconNotice,
  iconUploading,
  setIcon,
  removeCustomIcon,
  uploadIcon,
} from "../appearance/icons";
const error = ref("");
async function upload(event: Event) {
  const input = event.target as HTMLInputElement,
    file = input.files?.[0];
  if (!file) return;
  error.value = "";
  try {
    await uploadIcon(file);
  } catch (e) {
    error.value = e instanceof Error ? e.message : "图标上传失败。";
  }
  input.value = "";
}
</script>
<template>
  <section
    class="glass settings-panel icon-settings-panel"
    aria-labelledby="icon-settings-title"
  >
    <div class="section-heading" data-motion-reveal>
      <div>
        <h2 id="icon-settings-title">给终端换一个标识</h2>
        <p class="muted small">
          同时更换浏览器标签页图标和左上角标识，主题配色独立保留。
        </p>
      </div>
      <img
        class="icon-current-preview"
        :data-motion-key="iconPreferences.preset"
        :src="iconUrl"
        alt="当前网页图标"
        data-liquid-ignore
      />
    </div>
    <div class="icon-presets" aria-label="网页图标预设">
      <button
        v-for="item in ICON_PRESETS"
        :key="item.id"
        class="icon-preset"
        :aria-label="`图标：${item.name}`"
        :aria-pressed="iconPreferences.preset === item.id"
        @click="setIcon(item.id)"
      >
        <img :src="`/icons/${item.id}.svg`" alt="" /><strong>{{
          item.name
        }}</strong
        ><small>{{ item.description }}</small
        ><Check
          v-if="iconPreferences.preset === item.id"
          class="icon-preset-check"
          :size="15"
        />
      </button>
      <button
        v-if="iconPreferences.custom"
        class="icon-preset"
        aria-label="使用已上传的图标"
        :aria-pressed="iconPreferences.preset === 'custom'"
        @click="setIcon('custom')"
      >
        <img :src="iconPreferences.custom.data" alt="" /><strong>自定义</strong
        ><small>{{ iconPreferences.custom.name }}</small
        ><Check
          v-if="iconPreferences.preset === 'custom'"
          class="icon-preset-check"
          :size="15"
        />
      </button>
    </div>
    <div class="icon-upload-actions">
      <label class="button secondary"
        ><ImagePlus :size="17" />{{
          iconUploading ? "正在处理…" : "上传本地图标"
        }}<input
          type="file"
          accept="image/png,image/jpeg,image/webp"
          aria-label="选择网页图标图片"
          :disabled="iconUploading"
          @change="upload" /></label
      ><button class="button" @click="setIcon('pulse')">
        <RotateCcw :size="16" />恢复默认图标</button
      ><button
        v-if="iconPreferences.custom"
        class="button"
        :disabled="iconUploading"
        @click="removeCustomIcon"
      >
        <Trash2 :size="16" />删除上传图标
      </button>
    </div>
    <p class="muted small">
      PNG、JPG、WebP，最大 5 MB、1600 万像素。图片等比居中，保留透明区域，处理成
      256 × 256 静态图标；仅保存到当前浏览器。
    </p>
    <p v-if="error" class="notice error" role="alert">{{ error }}</p>
    <p v-if="iconNotice" class="notice" role="status">{{ iconNotice }}</p>
  </section>
</template>
<style scoped>
.icon-settings-panel {
  grid-column: 1 / -1;
}
.icon-current-preview {
  width: 46px;
  height: 46px;
  object-fit: contain;
  flex-shrink: 0;
}
.icon-presets {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(125px, 1fr));
  gap: 12px;
  margin: 22px 0;
}
.icon-preset {
  position: relative;
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 10px;
  border: 1px solid var(--line);
  border-radius: 16px;
  padding: 20px 10px 14px;
  background: var(--surface-soft);
  color: var(--text);
  min-width: 0;
}
.icon-preset[aria-pressed="true"] {
  border-color: var(--green);
  background: var(--green-soft);
}
.icon-preset img {
  width: 44px;
  height: 44px;
  object-fit: contain;
}
.icon-preset strong {
  font-size: calc(13px * var(--ui-text-scale, 1));
}
.icon-preset small {
  font-size: calc(10px * var(--ui-text-scale, 1));
  color: var(--muted);
  overflow-wrap: anywhere;
  line-height: 1.7;
}
.icon-preset-check {
  position: absolute;
  top: 10px;
  right: 10px;
  color: var(--green);
}
.icon-upload-actions {
  display: flex;
  flex-wrap: wrap;
  gap: 10px;
  margin-bottom: 14px;
}
.icon-upload-actions label {
  position: relative;
  overflow: hidden;
  cursor: pointer;
}
.icon-upload-actions input {
  position: absolute;
  inset: 0;
  width: 100%;
  opacity: 0;
  cursor: pointer;
}
.icon-upload-actions label:focus-within {
  outline: 2px solid var(--green);
  outline-offset: 3px;
}
</style>
