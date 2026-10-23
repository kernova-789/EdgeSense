<script setup lang="ts">
import { computed } from "vue";
import { Check, Minus, Plus, RotateCcw, Type } from "lucide-vue-next";
import {
  readabilityPreferences as preferences,
  effectiveOpaqueSurfaces,
  themeRequiresOpaque,
  resetReadability,
  setReadability,
} from "../appearance/readability";

const percent = computed(() => Math.round(preferences.value.fontScale * 100));
const options = [
  {
    key: "boldText",
    title: "加粗文字",
    description: "提高正文、数值与控件的字重。",
  },
  {
    key: "highContrast",
    title: "增强文字对比度",
    description: "加深辅助文字、图表刻度与分隔线。",
  },
  {
    key: "relaxedSpacing",
    title: "宽松行距",
    description: "增加说明文字与表单的阅读间距。",
  },
] as const;
function updateScale(event: Event) {
  setReadability({
    fontScale: Number((event.target as HTMLInputElement).value) / 100,
  });
}
function updateToggle(
  key: (typeof options)[number]["key"] | "opaqueSurfaces",
  event: Event,
) {
  setReadability({ [key]: (event.target as HTMLInputElement).checked });
}
</script>

<template>
  <section
    class="glass settings-panel readability-settings-panel"
    aria-labelledby="readability-title"
  >
    <div class="section-heading readability-heading" data-motion-reveal>
      <div>
        <div class="readability-eyebrow"><Type :size="15" />阅读偏好</div>
        <h2 id="readability-title">阅读与可读性</h2>
        <p class="small muted">即时应用于整个界面，自动保存在当前浏览器。</p>
      </div>
      <button
        type="button"
        class="button secondary small-button"
        @click="resetReadability"
      >
        <RotateCcw :size="15" />恢复默认阅读设置
      </button>
    </div>
    <div class="readability-layout">
      <div class="readability-controls">
        <div class="reading-size-control">
          <div class="section-heading">
            <label for="reading-font-size">字体大小</label
            ><output for="reading-font-size">{{ percent }}%</output>
          </div>
          <div class="reading-size-slider">
            <button
              type="button"
              class="reading-step"
              aria-label="减小字体"
              :disabled="percent <= 100"
              @click="
                setReadability({ fontScale: preferences.fontScale - 0.1 })
              "
            >
              <Minus :size="18" />
            </button>
            <input
              id="reading-font-size"
              type="range"
              min="100"
              max="150"
              step="10"
              :value="percent"
              :aria-valuetext="`${percent}%`"
              @input="updateScale"
            />
            <button
              type="button"
              class="reading-step"
              aria-label="增大字体"
              :disabled="percent >= 150"
              @click="
                setReadability({ fontScale: preferences.fontScale + 0.1 })
              "
            >
              <Plus :size="18" />
            </button>
          </div>
          <div class="reading-scale-labels" aria-hidden="true">
            <span>标准 100%</span><span>最大 150%</span>
          </div>
        </div>
        <label
          v-for="option in options"
          :key="option.key"
          class="reading-option"
        >
          <span
            ><strong>{{ option.title }}</strong
            ><small>{{ option.description }}</small></span
          >
          <input
            type="checkbox"
            role="switch"
            class="switch"
            :aria-label="option.title"
            :checked="preferences[option.key]"
            @change="updateToggle(option.key, $event)"
          />
        </label>
        <label class="reading-option">
          <span
            ><strong>不透明背景</strong
            ><small>{{
              themeRequiresOpaque
                ? "纯白 / 纯黑主题固定使用不透明背景；切回彩色主题后恢复原偏好。"
                : "关闭玻璃透视与反光，让文字背景更稳定。"
            }}</small></span
          >
          <input
            type="checkbox"
            role="switch"
            class="switch"
            aria-label="不透明背景"
            :checked="effectiveOpaqueSurfaces"
            :disabled="themeRequiresOpaque"
            @change="updateToggle('opaqueSurfaces', $event)"
          />
        </label>
      </div>
      <aside class="reading-preview" aria-label="阅读效果预览">
        <div
          class="reading-preview-label"
          :data-motion-key="`${preferences.boldText}:${preferences.highContrast}:${preferences.relaxedSpacing}`"
        >
          <Check :size="14" />实时预览
        </div>
        <h3>让每一条信息，都清晰可读。</h3>
        <p>在此调整字号、字重与对比度，找到适合触屏和电脑的阅读方式。</p>
        <div class="reading-preview-sample">
          <span>示例 · 振动有效值</span><strong>1.28 <small>g</small></strong>
        </div>
        <small class="muted">预览数值仅用于展示文字样式。</small>
      </aside>
    </div>
  </section>
</template>

<style scoped>
.readability-settings-panel {
  grid-column: 1 / -1;
  min-width: 0;
}
.readability-heading {
  gap: 18px;
  flex-wrap: wrap;
  margin-bottom: 26px;
}
.readability-heading h2 {
  margin: 0 0 7px;
}
.readability-eyebrow {
  display: flex;
  align-items: center;
  gap: 7px;
  margin-bottom: 9px;
  color: var(--green);
  font-size: calc(11px * var(--ui-text-scale, 1));
  font-weight: 650;
}
.readability-layout {
  display: grid;
  grid-template-columns: minmax(0, 1.2fr) minmax(0, 1fr);
  gap: 32px;
  align-items: start;
}
.readability-controls {
  min-width: 0;
}
.reading-size-control {
  margin-bottom: 12px;
}
.reading-size-control label,
.reading-option strong {
  font-size: calc(14px * var(--ui-text-scale, 1));
  font-weight: 600;
}
.reading-size-control output {
  color: var(--green);
  font-size: calc(15px * var(--ui-text-scale, 1));
  font-variant-numeric: tabular-nums;
}
.reading-size-slider {
  display: flex;
  align-items: center;
  gap: 14px;
  margin-top: 12px;
}
.reading-size-slider input {
  flex: 1;
  min-width: 0;
  height: 44px;
  accent-color: var(--green);
  cursor: pointer;
}
.reading-step {
  display: grid;
  place-items: center;
  width: 44px;
  height: 44px;
  flex-shrink: 0;
  border: 1px solid var(--line);
  border-radius: 12px;
  background: var(--surface-soft);
  color: var(--text);
}
.reading-scale-labels {
  display: flex;
  justify-content: space-between;
  padding: 0 58px;
  color: var(--muted);
  font-size: calc(11px * var(--ui-text-scale, 1));
}
.reading-option {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 20px;
  padding: 17px 0;
  border-bottom: 1px solid var(--line);
  cursor: pointer;
  min-height: 68px;
}
.reading-option:last-child {
  border-bottom: 0;
  padding-bottom: 0;
}
.reading-option > span {
  min-width: 0;
}
.reading-option small {
  display: block;
  color: var(--muted);
  line-height: 1.7;
  margin-top: 5px;
  font-size: calc(12px * var(--ui-text-scale, 1));
}
.reading-option input.switch {
  margin: 0;
  flex-shrink: 0;
}
.reading-preview {
  min-width: 0;
  padding: 26px;
  border: 1px solid var(--line);
  border-radius: 20px;
  background: var(--surface-soft);
}
.reading-preview-label {
  display: flex;
  align-items: center;
  gap: 6px;
  color: var(--green);
  font-size: calc(11px * var(--ui-text-scale, 1));
  margin-bottom: 25px;
}
.reading-preview h3 {
  font-size: calc(21px * var(--ui-text-scale, 1));
  line-height: 1.5;
  margin-bottom: 15px;
}
.reading-preview p {
  font-size: calc(13px * var(--ui-text-scale, 1));
  color: var(--muted);
}
.reading-preview-sample {
  padding: 23px 0;
  margin: 22px 0 17px;
  border-top: 1px solid var(--line);
  border-bottom: 1px solid var(--line);
}
.reading-preview-sample > span {
  display: block;
  color: var(--muted);
  font-size: calc(12px * var(--ui-text-scale, 1));
  margin-bottom: 8px;
}
.reading-preview-sample > strong {
  font-size: calc(32px * var(--ui-text-scale, 1));
  font-weight: 550;
  font-variant-numeric: tabular-nums;
}
.reading-preview-sample strong small {
  color: var(--muted);
  font-size: calc(14px * var(--ui-text-scale, 1));
}
@media (max-width: 900px) {
  .readability-layout {
    grid-template-columns: minmax(0, 1fr);
    gap: 26px;
  }
}
@media (max-width: 480px) {
  .reading-preview {
    padding: 20px;
  }
  .readability-heading .button {
    width: 100%;
    justify-content: center;
  }
}
</style>
