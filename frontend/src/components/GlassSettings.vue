<script setup lang="ts">
import { computed } from "vue";
import { Check, RotateCcw, SlidersHorizontal, Sparkles } from "lucide-vue-next";
import {
  GLASS_TRANSPARENCY_RANGE,
  glassClarityLabel,
  glassClarityTier,
  type GlassTint,
} from "../liquid-glass/appearance";
import {
  glassAppearance,
  glassPreference,
  resetGlassAppearance,
  setGlassPreference,
  setGlassTint,
  setGlassTransparency,
} from "../liquid-glass/preferences";
import { glassRenderer } from "../liquid-glass/useLiquidGlass";
import { effectiveOpaqueSurfaces } from "../appearance/readability";

const clarityLabel = computed(() =>
  glassClarityLabel(glassAppearance.value.transparency),
);
const clarityTier = computed(() =>
  glassClarityTier(glassAppearance.value.transparency),
);
const gpuAvailable = computed(() =>
  /^(webgl2?|webgpu)$/.test(glassRenderer.value),
);
const transparencyProgress = computed(() => {
  const { min, max } = GLASS_TRANSPARENCY_RANGE;
  return `${((glassAppearance.value.transparency - min) / (max - min)) * 100}%`;
});

const modes = [
  { id: "auto", swatch: "clear", name: "通透玻璃", description: "利用 GPU 实时折射壁纸，适合桌面" },
  { id: "edge", swatch: "edge", name: "边缘折射", description: "仅折射导航边缘，适合触摸屏" },
  { id: "reduced", swatch: "soft", name: "柔和显示", description: "关闭折射，保留染色和背景模糊" },
] as const;

const colors: Array<{ id: GlassTint; name: string }> = [
  { id: "theme", name: "跟随主题" },
  { id: "neutral", name: "中性" },
  { id: "ocean", name: "海盐青" },
  { id: "violet", name: "淡紫" },
];

function onTransparencyInput(event: Event) {
  setGlassTransparency(Number((event.target as HTMLInputElement).value));
}
</script>

<template>
  <section
    class="glass settings-panel glass-settings-panel"
    aria-labelledby="glass-settings-title"
  >
    <div class="section-heading glass-settings-heading" data-motion-reveal>
      <div>
        <div class="glass-settings-eyebrow">
          <SlidersHorizontal :size="14" />LIQUID GLASS
        </div>
        <h2 id="glass-settings-title">液态玻璃质感</h2>
        <p class="muted small">
          调节导航和工具栏的透光度与色调。波形图和读数始终保留清晰的底色。
        </p>
      </div>
      <button
        type="button"
        class="button secondary small-button"
        @click="resetGlassAppearance"
      >
        <RotateCcw :size="15" />恢复默认
      </button>
    </div>

    <div class="glass-settings-layout">
      <!-- Left: Interactive Live Optical Preview -->
      <div class="glass-preview-column">
        <div class="glass-preview-scene" aria-hidden="true">
          <span class="preview-orbit orbit-one" />
          <span class="preview-orbit orbit-two" />
          <span class="preview-orbit orbit-three" />
          <span class="preview-grid" />
          <div class="preview-type">Edge<span>Sense.</span></div>
          <div class="preview-signal-bars">
            <span style="height: 36%" />
            <span style="height: 78%" />
            <span style="height: 54%" />
            <span style="height: 92%" />
            <span style="height: 64%" />
          </div>
          <div
            class="glass-effect-preview"
            :data-clarity="clarityTier"
          />
          <span class="preview-caption">LIQUID GLASS</span>
        </div>

        <div class="glass-preview-description">
          <span class="glass-preview-label" :data-motion-key="clarityTier">
            <Sparkles :size="14" />实时材质预览
          </span>
          <span class="tiny-tag">
            {{ clarityLabel }} · {{ glassAppearance.transparency }}%
          </span>
        </div>

        <p
          v-if="effectiveOpaqueSurfaces"
          class="small muted glass-mode-note"
          role="status"
        >
          当前已开启“不透明背景”或纯色主题。透光度设置会自动保留，关闭不透明背景后恢复生效。
        </p>
        <p
          v-else-if="glassRenderer === 'pending'"
          class="small muted glass-mode-note"
          role="status"
        >
          正在初始化实时液态玻璃渲染…
        </p>
        <p v-else-if="glassRenderer === 'edge'" class="small muted glass-mode-note" role="status">
          仅折射导航栏边缘，中心文字保持清晰。滚动时自动增强背景遮挡。
        </p>
        <p
          v-else-if="!gpuAvailable"
          class="small muted glass-mode-note"
          role="status"
        >
          当前以 CSS 柔和模式渲染，玻璃透光度与毛玻璃模糊程度仍会实时生效。
        </p>
        <p v-else class="small muted glass-mode-note">
          拖动滑块即可实时查看从厚重毛玻璃到极致全透的平滑变化，设置会自动保存在当前浏览器。
        </p>
      </div>

      <!-- Right: Transmittance Slider + Tint + Display Mode -->
      <div class="glass-adjustments">
        <fieldset class="glass-transparency-fieldset">
          <div class="glass-slider-control glass-transparency-control">
            <div class="glass-slider-heading">
              <label for="glass-transparency">玻璃透光度</label>
              <output for="glass-transparency">
                {{ glassAppearance.transparency }}% · {{ clarityLabel }}
              </output>
            </div>
            <p id="glass-help-transparency">
              向左滑动增加磨砂感，向右滑动让背景更清晰。图表滚入导航栏下方时会自动加强遮挡。
            </p>
            <input
              id="glass-transparency"
              type="range"
              :min="GLASS_TRANSPARENCY_RANGE.min"
              :max="GLASS_TRANSPARENCY_RANGE.max"
              :step="GLASS_TRANSPARENCY_RANGE.step"
              :value="glassAppearance.transparency"
              :aria-valuetext="`${glassAppearance.transparency}%（${clarityLabel}）`"
              aria-describedby="glass-help-transparency"
              :style="{ '--range-progress': transparencyProgress }"
              @input="onTransparencyInput"
            />
            <div class="transparency-scale" aria-hidden="true">
              <span>0% 毛玻璃</span>
              <span>50% 均衡通透</span>
              <span>100% 极致透亮</span>
            </div>
          </div>
        </fieldset>

        <fieldset class="glass-tint-fieldset">
          <legend>玻璃色调</legend>
          <div
            class="glass-tint-options"
            role="radiogroup"
            aria-label="玻璃色调"
          >
            <label
              v-for="color in colors"
              :key="color.id"
              :class="{ selected: glassAppearance.tint === color.id }"
            >
              <input
                type="radio"
                name="glass-tint"
                :value="color.id"
                :checked="glassAppearance.tint === color.id"
                @change="setGlassTint(color.id)"
              />
              <span
                :class="['tint-dot', `tint-${color.id}`]"
                aria-hidden="true"
              />
              {{ color.name }}
            </label>
          </div>
          <p class="glass-tint-note muted">
            控制悬浮导航栏、顶部工具栏与预览镜面的染色倾向，默认随当前色彩主题自动协调。
          </p>
        </fieldset>

        <fieldset class="glass-preference">
          <legend>显示方式</legend>
          <div class="material-options">
            <button
              v-for="mode in modes"
              :key="mode.id"
              type="button"
              :aria-pressed="glassPreference === mode.id"
              :class="{ selected: glassPreference === mode.id }"
              @click="setGlassPreference(mode.id)"
            >
              <span class="material-swatch" :class="`${mode.swatch}-swatch`" aria-hidden="true"><i /></span>
              <span>
                <strong>{{ mode.name }}</strong>
                <small>{{ mode.description }}</small>
              </span>
              <Check v-if="glassPreference === mode.id" :size="16" />
            </button>
          </div>
        </fieldset>
      </div>
    </div>
  </section>
</template>

<style scoped>
.glass-settings-panel {
  grid-column: 1 / -1;
  padding: 28px;
}
.glass-settings-heading {
  gap: 20px;
  align-items: start;
  margin-bottom: 26px;
}
.glass-settings-heading h2 {
  margin-bottom: 8px;
  font-size: calc(22px * var(--ui-text-scale, 1));
  letter-spacing: -0.5px;
}
.glass-settings-heading p {
  line-height: 1.7;
}
.glass-settings-eyebrow {
  display: flex;
  align-items: center;
  gap: 7px;
  color: var(--green);
  font-size: calc(9.5px * var(--ui-text-scale, 1));
  font-weight: 650;
  letter-spacing: 2px;
  margin-bottom: 10px;
}
.glass-settings-heading .button {
  flex-shrink: 0;
}
.glass-settings-layout {
  display: grid;
  grid-template-columns: minmax(250px, 0.92fr) minmax(0, 1.65fr);
  gap: 30px;
  align-items: start;
}
.glass-preview-column {
  position: relative;
  min-width: 0;
}
.glass-preview-scene {
  position: relative;
  height: 292px;
  overflow: hidden;
  border-radius: 24px;
  background: linear-gradient(140deg, #98e0da 0%, #6cb2d8 48%, #a99be6 100%);
  border: 1px solid var(--glass-rim);
  isolation: isolate;
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.55);
}
:global([data-theme="dark"] .glass-preview-scene) {
  background: linear-gradient(140deg, #0f4858 0%, #24406e 50%, #5b3b75 100%);
}
.preview-orbit {
  position: absolute;
  border-radius: 50%;
}
.orbit-one {
  width: 210px;
  height: 210px;
  background: radial-gradient(circle at 35% 35%, #a8ffeb, #2bb5a5 72%);
  left: -68px;
  top: -54px;
}
.orbit-two {
  width: 250px;
  height: 250px;
  background: radial-gradient(circle at 40% 40%, #e1d7ff, #7e69d4 75%);
  right: -84px;
  bottom: -64px;
}
.orbit-three {
  width: 122px;
  height: 122px;
  background: radial-gradient(circle at 35% 35%, #ffe6b3, #f09565 78%);
  left: 52%;
  top: 52%;
  transform: translate(-50%, -50%);
  opacity: 0.9;
}
:global([data-theme="dark"] .orbit-one) {
  background: radial-gradient(circle at 35% 35%, #5fd5cc, #186a73 75%);
}
:global([data-theme="dark"] .orbit-two) {
  background: radial-gradient(circle at 40% 40%, #9b8df2, #4d357e 75%);
}
:global([data-theme="dark"] .orbit-three) {
  background: radial-gradient(circle at 35% 35%, #f2b47c, #a45642 78%);
  opacity: 0.78;
}
.preview-grid {
  position: absolute;
  inset: 0;
  background-image:
    linear-gradient(#ffffff40 1px, transparent 1px),
    linear-gradient(90deg, #ffffff40 1px, transparent 1px);
  background-size: 28px 28px;
  transform: rotate(-11deg) scale(1.3);
}
.preview-type {
  position: absolute;
  left: 22px;
  top: 22px;
  font-size: calc(29px * var(--ui-text-scale, 1));
  font-weight: 700;
  letter-spacing: -1px;
  line-height: 1.05;
  color: #13394b;
  text-shadow: 0 1px 10px rgba(255, 255, 255, 0.35);
}
.preview-type span {
  opacity: 0.78;
}
:global([data-theme="dark"] .preview-type) {
  color: #eaf9fa;
  text-shadow: 0 2px 14px rgba(0, 10, 24, 0.45);
}
.preview-signal-bars {
  position: absolute;
  right: 22px;
  bottom: 42px;
  height: 82px;
  display: flex;
  align-items: flex-end;
  gap: 8px;
}
.preview-signal-bars span {
  width: 11px;
  border-radius: 999px;
  background: linear-gradient(
    180deg,
    rgba(255, 255, 255, 0.92),
    rgba(255, 255, 255, 0.25)
  );
}
.glass-effect-preview {
  position: absolute;
  width: 184px;
  height: 152px;
  top: 76px;
  left: calc(50% - 92px);
  border-radius: 30px;
  background: var(--glass-chrome-fill, var(--sidebar));
  border: 1px solid var(--glass-rim);
  backdrop-filter: blur(var(--glass-chrome-blur, 12px))
    saturate(var(--glass-chrome-saturate, 1.7))
    brightness(var(--glass-chrome-brightness, 1.05));
  -webkit-backdrop-filter: blur(var(--glass-chrome-blur, 12px))
    saturate(var(--glass-chrome-saturate, 1.7))
    brightness(var(--glass-chrome-brightness, 1.05));
  box-shadow:
    0 22px 42px rgba(14, 38, 66, 0.22),
    inset 0 2px 1.5px var(--glass-inset-top, rgba(255, 255, 255, 0.9)),
    inset 1.5px 0 1px var(--glass-inset-side, rgba(255, 255, 255, 0.55)),
    inset 0 -2px 3px var(--glass-inset-bottom, rgba(255, 255, 255, 0.35)),
    inset 0 14px 26px var(--glass-inner-glow, rgba(255, 255, 255, 0.16));
  overflow: hidden;
  transition:
    background 0.18s ease,
    backdrop-filter 0.18s ease,
    border-color 0.18s ease,
    box-shadow 0.18s ease;
}
.glass-effect-preview::before {
  content: "";
  position: absolute;
  inset: 0;
  border-radius: inherit;
  pointer-events: none;
  background: linear-gradient(
    132deg,
    var(--glass-glint, rgba(255, 255, 255, 0.34)) 0%,
    transparent 34%,
    transparent 68%,
    var(--glass-glint, rgba(255, 255, 255, 0.24)) 100%
  );
  opacity: var(--glass-specular-opacity, 0.8);
}
.glass-effect-preview[data-clarity="ultra"] {
  border-width: 1.5px;
  box-shadow:
    0 24px 48px rgba(10, 36, 66, 0.2),
    0 0 0 0.5px rgba(255, 255, 255, 0.55),
    inset 0 2px 2px rgba(255, 255, 255, 0.96),
    inset 2px 0 1.5px rgba(255, 255, 255, 0.7),
    inset 0 -2px 3px rgba(255, 255, 255, 0.52),
    inset -1.5px 0 2px rgba(200, 240, 255, 0.36),
    inset 0 16px 30px rgba(255, 255, 255, 0.14);
}
.preview-caption {
  position: absolute;
  bottom: 15px;
  left: 20px;
  letter-spacing: 2.8px;
  font-size: calc(9px * var(--ui-text-scale, 1));
  color: #163d52;
  font-weight: 700;
  opacity: 0.78;
}
:global([data-theme="dark"] .preview-caption) {
  color: #d6ecf5;
}
.glass-preview-description {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 14px;
}
.glass-preview-label {
  display: flex;
  gap: 6px;
  align-items: center;
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 600;
}
.glass-mode-note {
  line-height: 1.75;
  margin-top: 12px;
}
.glass-adjustments {
  min-width: 0;
  display: flex;
  flex-direction: column;
  gap: 22px;
}
fieldset {
  border: 0;
  min-width: 0;
  margin: 0;
  padding: 0;
}
legend {
  font-size: calc(13px * var(--ui-text-scale, 1));
  font-weight: 650;
  margin-bottom: 12px;
}

/* Transmittance Slider Card */
.glass-transparency-control {
  padding: 20px 22px;
  border-radius: 18px;
  border: 1px solid var(--line);
  background: color-mix(in srgb, var(--surface-soft) 68%, transparent);
}
.glass-slider-heading {
  display: flex;
  gap: 10px;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
}
.glass-slider-heading label {
  font-size: calc(14px * var(--ui-text-scale, 1));
  font-weight: 650;
}
.glass-slider-heading output {
  color: var(--green-dark, var(--green));
  background: var(--green-soft);
  padding: 4px 12px;
  border-radius: 999px;
  font-size: calc(12.5px * var(--ui-text-scale, 1));
  font-variant-numeric: tabular-nums;
  font-weight: 700;
}
.glass-slider-control p {
  color: var(--muted);
  font-size: calc(12px * var(--ui-text-scale, 1));
  margin: 8px 0 10px;
  line-height: 1.65;
}
.glass-slider-control input[type="range"] {
  display: block;
  width: 100%;
  min-height: 40px;
  height: 40px;
  margin: 0;
  padding: 0;
  border: 0;
  border-radius: 0;
  box-shadow: none;
  background: transparent;
  appearance: none;
  -webkit-appearance: none;
  cursor: pointer;
}
.glass-slider-control input[type="range"]::-webkit-slider-runnable-track {
  height: 7px;
  border-radius: 999px;
  background: linear-gradient(
    to right,
    var(--green) var(--range-progress),
    var(--line) var(--range-progress)
  );
}
.glass-slider-control input[type="range"]::-moz-range-track {
  height: 7px;
  border-radius: 999px;
  background: var(--line);
}
.glass-slider-control input[type="range"]::-moz-range-progress {
  height: 7px;
  border-radius: 999px;
  background: var(--green);
}
.glass-slider-control input[type="range"]::-webkit-slider-thumb {
  appearance: none;
  -webkit-appearance: none;
  width: 24px;
  height: 24px;
  border-radius: 50%;
  margin-top: -8.5px;
  background: var(--surface-solid);
  border: 2px solid var(--green);
  box-shadow: 0 3px 10px rgba(16, 46, 70, 0.25);
}
.glass-slider-control input[type="range"]::-moz-range-thumb {
  width: 24px;
  height: 24px;
  border-radius: 50%;
  background: var(--surface-solid);
  border: 2px solid var(--green);
  box-shadow: 0 3px 10px rgba(16, 46, 70, 0.25);
}
.glass-slider-control input[type="range"]:focus-visible {
  outline: 2px solid var(--green);
  outline-offset: 4px;
  border-radius: 6px;
}
.transparency-scale {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 4px;
  font-size: calc(11px * var(--ui-text-scale, 1));
  color: var(--muted);
  font-variant-numeric: tabular-nums;
}

/* Glass Tint */
.glass-tint-note {
  font-size: calc(11.5px * var(--ui-text-scale, 1));
  line-height: 1.65;
  margin-top: 10px;
}
.glass-tint-options {
  display: flex;
  gap: 8px;
  flex-wrap: wrap;
}
.glass-tint-options label {
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 7px;
  min-height: 40px;
  padding: 7px 13px;
  border: 1px solid var(--line);
  border-radius: 12px;
  font-size: calc(12px * var(--ui-text-scale, 1));
  cursor: pointer;
  position: relative;
}
.glass-tint-options label.selected {
  border-color: var(--green);
  background: var(--green-soft);
}
.glass-tint-options label:focus-within {
  outline: 3px solid var(--green);
  outline-offset: 3px;
}
.glass-tint-options input {
  position: absolute;
  width: 1px;
  height: 1px;
  opacity: 0;
}
.tint-dot {
  width: 13px;
  height: 13px;
  border-radius: 50%;
  border: 1px solid #6c8a9333;
  background: linear-gradient(135deg, #e5f1f5, #4d667d);
}
.tint-neutral {
  background: #c2cbd3;
}
.tint-ocean {
  background: #81c7bd;
}
.tint-violet {
  background: #b8a6d5;
}

.edge-swatch i {
  border-radius: 50%;
  background: transparent;
  box-shadow: inset 0 2px 3px #fffe, inset 0 -3px 4px #34598a70, 0 2px 6px #16315736;
}

/* Material choices wrap with the settings panel. */
.glass-preference .material-options {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(min(100%, 180px), 1fr));
  gap: 10px;
}

@media (prefers-reduced-transparency: reduce) {
  .glass-effect-preview {
    background: var(--surface-solid);
    backdrop-filter: none;
    -webkit-backdrop-filter: none;
  }
}
@media (max-width: 1080px) {
  .glass-settings-layout {
    grid-template-columns: minmax(220px, 0.85fr) minmax(0, 1.35fr);
    gap: 24px;
  }
  .glass-preference .material-options {
    grid-template-columns: 1fr;
  }
}
@media (max-width: 820px) {
  .glass-settings-panel {
    padding: 22px;
  }
  .glass-settings-layout {
    grid-template-columns: 1fr;
  }
  .glass-settings-heading {
    flex-wrap: wrap;
  }
}
@media (max-width: 480px) {
  .glass-settings-panel {
    padding: 18px;
  }
  .glass-settings-heading h2 {
    font-size: calc(20px * var(--ui-text-scale, 1));
  }
}
</style>
