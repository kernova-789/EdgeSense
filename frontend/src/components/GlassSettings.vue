<script setup lang="ts">
import { computed } from "vue";
import {
  Check,
  ChevronDown,
  RotateCcw,
  SlidersHorizontal,
  Sparkles,
} from "lucide-vue-next";
import {
  ADVANCED_GLASS_CONTROLS,
  BASIC_GLASS_CONTROLS,
  GLASS_PRESETS,
  GLASS_RANGES,
  matchingGlassPreset,
  type GlassControl,
  type GlassNumericKey,
  type GlassTint,
} from "../liquid-glass/appearance";
import {
  glassAppearance,
  glassPreference,
  resetGlassAppearance,
  setGlassAppearance,
  setGlassPreference,
} from "../liquid-glass/preferences";
import { glassRenderer } from "../liquid-glass/useLiquidGlass";
import { effectiveOpaqueSurfaces } from "../appearance/readability";

const preset = computed(() => matchingGlassPreset(glassAppearance.value));
const gpuAvailable = computed(() =>
  /^(webgl2?|webgpu)$/.test(glassRenderer.value),
);
const colors: Array<{ id: GlassTint; name: string }> = [
  { id: "theme", name: "跟随主题" },
  { id: "neutral", name: "中性" },
  { id: "ocean", name: "海盐青" },
  { id: "violet", name: "淡紫" },
];
const cssControls = new Set<GlassNumericKey>([
  "blur",
  "tintStrength",
  "highlight",
]);

function updateNumber(key: GlassNumericKey, event: Event) {
  setGlassAppearance({
    [key]: Number((event.target as HTMLInputElement).value),
  });
}
function toggle(key: "fluid" | "specular", event: Event) {
  setGlassAppearance({ [key]: (event.target as HTMLInputElement).checked });
}
function progress(key: GlassNumericKey) {
  const { min, max } = GLASS_RANGES[key];
  return `${((glassAppearance.value[key] - min) / (max - min)) * 100}%`;
}
function display(control: GlassControl) {
  const value = glassAppearance.value[control.key];
  if (control.unit === "px") return `${Number(value.toFixed(1))} px`;
  if (control.unit === "times") return `${value.toFixed(2)}×`;
  return `${Math.round((value / GLASS_RANGES[control.key].max) * 100)}%`;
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
          <SlidersHorizontal :size="14" />PERSONALIZE
        </div>
        <h2 id="glass-settings-title">调出你的玻璃质感</h2>
        <p class="muted small">
          实时应用于导航与顶部工具栏，自动保存在当前浏览器。
        </p>
      </div>
      <button
        type="button"
        class="button secondary small-button"
        @click="resetGlassAppearance"
      >
        <RotateCcw :size="15" />恢复默认玻璃效果
      </button>
    </div>

    <div class="glass-settings-layout">
      <div class="glass-preview-column">
        <div class="glass-preview-scene" aria-hidden="true">
          <span class="preview-orbit orbit-one" /><span
            class="preview-orbit orbit-two"
          />
          <span class="preview-grid" />
          <div class="preview-type">Edge<span>Sense.</span></div>
          <div
            class="glass-effect-preview"
            data-liquid-glass
            data-liquid-kind="preview"
          />
          <span class="preview-caption">MADE OF LIGHT</span>
        </div>
        <div class="glass-preview-description">
          <span class="glass-preview-label" :data-motion-key="preset"
            ><Sparkles :size="14" />实时材质预览</span
          >
          <span class="tiny-tag">{{
            preset === "custom"
              ? "自定义"
              : GLASS_PRESETS.find((p) => p.id === preset)?.name
          }}</span>
        </div>
        <fieldset class="glass-preference">
          <legend>显示方式</legend>
          <div class="material-options">
            <button
              type="button"
              :aria-pressed="glassPreference === 'auto'"
              :class="{ selected: glassPreference === 'auto' }"
              @click="setGlassPreference('auto')"
            >
              <span class="material-swatch clear-swatch" aria-hidden="true"
                ><i
              /></span>
              <span
                ><strong>通透玻璃</strong
                ><small>光线折射与细腻的边缘质感</small></span
              >
              <Check v-if="glassPreference === 'auto'" :size="16" />
            </button>
            <button
              type="button"
              :aria-pressed="glassPreference === 'reduced'"
              :class="{ selected: glassPreference === 'reduced' }"
              @click="setGlassPreference('reduced')"
            >
              <span class="material-swatch soft-swatch" aria-hidden="true"
                ><i
              /></span>
              <span
                ><strong>柔和显示</strong
                ><small>减少动态效果，更适合持续监测</small></span
              >
              <Check v-if="glassPreference === 'reduced'" :size="16" />
            </button>
          </div>
        </fieldset>
        <p
          v-if="effectiveOpaqueSurfaces"
          class="small muted glass-mode-note"
          role="status"
        >
          当前使用不透明背景。玻璃参数会保留，关闭“不透明背景”并使用彩色主题后恢复显示。
        </p>
        <p
          v-else-if="glassRenderer === 'pending'"
          class="small muted glass-mode-note"
          role="status"
        >
          正在准备玻璃预览…
        </p>
        <p
          v-else-if="!gpuAvailable"
          class="small muted glass-mode-note"
          role="status"
        >
          当前使用柔和显示，可调柔化、染色和边缘高光。折射等光学参数会保留，在通透玻璃可用时生效。
        </p>
        <p v-else class="small muted glass-mode-note">
          拖动滑块即可查看变化。系统开启减少动态效果或减少透明度时，会自动使用柔和显示。
        </p>
      </div>

      <div class="glass-adjustments">
        <fieldset class="glass-preset-fieldset">
          <legend>从喜欢的风格开始</legend>
          <div class="glass-presets">
            <button
              v-for="item in GLASS_PRESETS"
              :key="item.id"
              type="button"
              :aria-pressed="preset === item.id"
              :class="{ selected: preset === item.id }"
              @click="setGlassAppearance(item.values)"
            >
              <span
                :class="['preset-gem', `preset-${item.id}`]"
                aria-hidden="true"
              />
              <strong>{{ item.name }}</strong
              ><small>{{ item.description }}</small>
              <Check
                v-if="preset === item.id"
                class="preset-check"
                :size="14"
              />
            </button>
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
                @change="setGlassAppearance({ tint: color.id })"
              />
              <span
                :class="['tint-dot', `tint-${color.id}`]"
                aria-hidden="true"
              />{{ color.name }}
            </label>
          </div>
          <p class="glass-tint-note muted">
            作用于导航、顶部工具栏和预览；染色深度为 0 时不着色。
          </p>
        </fieldset>

        <div class="glass-slider-grid">
          <div
            v-for="control in BASIC_GLASS_CONTROLS"
            :key="control.key"
            class="glass-slider-control"
            :class="{
              'control-unavailable':
                !gpuAvailable && !cssControls.has(control.key),
            }"
          >
            <div class="glass-slider-heading" data-motion-reveal>
              <label :for="`glass-${control.key}`">{{ control.label }}</label
              ><output :for="`glass-${control.key}`">{{
                display(control)
              }}</output>
            </div>
            <p :id="`glass-help-${control.key}`">{{ control.description }}</p>
            <input
              :id="`glass-${control.key}`"
              type="range"
              :min="GLASS_RANGES[control.key].min"
              :max="GLASS_RANGES[control.key].max"
              :step="GLASS_RANGES[control.key].step"
              :value="glassAppearance[control.key]"
              :aria-valuetext="display(control)"
              :aria-describedby="`glass-help-${control.key}`"
              :disabled="!gpuAvailable && !cssControls.has(control.key)"
              :style="{ '--range-progress': progress(control.key) }"
              @input="updateNumber(control.key, $event)"
            />
          </div>
        </div>

        <details
          class="glass-advanced"
          data-motion-details=".glass-slider-heading"
        >
          <summary>
            <span><SlidersHorizontal :size="15" />高级光学与交互</span
            ><ChevronDown :size="16" />
          </summary>
          <fieldset :disabled="!gpuAvailable">
            <legend class="sr-only">高级玻璃参数</legend>
            <div class="glass-slider-grid">
              <div
                v-for="control in ADVANCED_GLASS_CONTROLS"
                :key="control.key"
                class="glass-slider-control"
                :class="{
                  'control-unavailable':
                    !gpuAvailable ||
                    (control.key.startsWith('interaction') &&
                      !glassAppearance.fluid),
                }"
              >
                <div class="glass-slider-heading">
                  <label :for="`glass-${control.key}`">{{
                    control.label
                  }}</label
                  ><output :for="`glass-${control.key}`">{{
                    display(control)
                  }}</output>
                </div>
                <p :id="`glass-help-${control.key}`">
                  {{ control.description }}
                </p>
                <input
                  :id="`glass-${control.key}`"
                  type="range"
                  :min="GLASS_RANGES[control.key].min"
                  :max="GLASS_RANGES[control.key].max"
                  :step="GLASS_RANGES[control.key].step"
                  :value="glassAppearance[control.key]"
                  :aria-valuetext="display(control)"
                  :aria-describedby="`glass-help-${control.key}`"
                  :disabled="
                    control.key.startsWith('interaction') &&
                    !glassAppearance.fluid
                  "
                  :style="{ '--range-progress': progress(control.key) }"
                  @input="updateNumber(control.key, $event)"
                />
              </div>
            </div>
            <label class="glass-toggle-row">
              <span
                ><strong>触摸流体形变</strong
                ><small>玻璃跟随鼠标或手指轻微流动</small></span
              >
              <input
                type="checkbox"
                role="switch"
                aria-label="触摸流体形变"
                :checked="glassAppearance.fluid"
                @change="toggle('fluid', $event)"
              />
            </label>
            <label class="glass-toggle-row">
              <span
                ><strong>动态高光</strong
                ><small>让反光缓慢流动；开启后会增加图形处理负载</small></span
              >
              <input
                type="checkbox"
                role="switch"
                aria-label="动态高光"
                :checked="glassAppearance.specular"
                @change="toggle('specular', $event)"
              />
            </label>
          </fieldset>
        </details>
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
  margin-bottom: 28px;
}
.glass-settings-heading h2 {
  margin-bottom: 9px;
  font-size: calc(22px * var(--ui-text-scale, 1));
  letter-spacing: -0.6px;
}
.glass-settings-heading p {
  line-height: 1.7;
}
.glass-settings-eyebrow {
  display: flex;
  align-items: center;
  gap: 7px;
  color: var(--green);
  font-size: calc(9px * var(--ui-text-scale, 1));
  font-weight: 600;
  letter-spacing: 2px;
  margin-bottom: 12px;
}
.glass-settings-heading .button {
  flex-shrink: 0;
}
.glass-settings-layout {
  display: grid;
  grid-template-columns: minmax(220px, 0.85fr) minmax(0, 1.8fr);
  gap: 32px;
  align-items: start;
}
.glass-preview-column {
  position: relative;
  min-width: 0;
}
.glass-preview-scene {
  position: relative;
  height: 280px;
  overflow: hidden;
  border-radius: 21px;
  background: linear-gradient(145deg, #c6e9e2, #95bccd 55%, #c8bce4);
  border: 1px solid var(--glass-rim);
  isolation: isolate;
}
:global([data-theme="dark"] .glass-preview-scene) {
  background: linear-gradient(145deg, #153f49, #293e5a 55%, #594667);
}
.preview-orbit {
  position: absolute;
  width: 225px;
  height: 225px;
  border-radius: 50%;
}
.orbit-one {
  background: linear-gradient(140deg, #5ac5b6, #a3ead5);
  left: -105px;
  top: -95px;
}
.orbit-two {
  background: linear-gradient(140deg, #cdd7ff, #988ac4);
  right: -135px;
  bottom: -70px;
  width: 290px;
  height: 290px;
}
:global([data-theme="dark"] .orbit-one) {
  background: linear-gradient(140deg, #207777, #65a8a4);
}
:global([data-theme="dark"] .orbit-two) {
  background: linear-gradient(140deg, #626895, #5c4981);
}
.preview-grid {
  position: absolute;
  inset: 0;
  background-image:
    linear-gradient(#ffffff25 1px, transparent 1px),
    linear-gradient(90deg, #ffffff25 1px, transparent 1px);
  background-size: 32px 32px;
  transform: rotate(-12deg) scale(1.3);
}
.preview-type {
  position: absolute;
  left: 22px;
  top: 23px;
  font-size: calc(28px * var(--ui-text-scale, 1));
  font-weight: 650;
  letter-spacing: -1px;
  line-height: 1.08;
  color: #224c5c;
}
.preview-type span {
  display: inline;
}
:global([data-theme="dark"] .preview-type) {
  color: #e0f4f3;
}
.glass-effect-preview {
  position: absolute;
  width: 160px;
  height: 148px;
  top: 83px;
  left: calc(50% - 80px);
  border-radius: 27px;
  background: var(--sidebar);
  border: 1px solid var(--glass-rim);
  backdrop-filter: blur(var(--glass-fallback-blur));
  -webkit-backdrop-filter: blur(var(--glass-fallback-blur));
  box-shadow: 0 16px 30px #183f5922;
}
.glass-effect-preview[data-liquid-active="true"] {
  background: transparent;
  backdrop-filter: blur(var(--glass-blur));
  -webkit-backdrop-filter: blur(var(--glass-blur));
}
:global(
  [data-glass-content="compositor"]
    .glass-effect-preview[data-liquid-active="true"]
) {
  background: color-mix(in srgb, var(--sidebar) 65%, transparent);
  backdrop-filter: blur(var(--glass-fallback-blur));
  -webkit-backdrop-filter: blur(var(--glass-fallback-blur));
}
.preview-caption {
  position: absolute;
  bottom: 17px;
  left: 22px;
  letter-spacing: 3px;
  font-size: calc(9px * var(--ui-text-scale, 1));
  color: #2f5266;
  font-weight: 600;
}
:global([data-theme="dark"] .preview-caption) {
  color: #ccdfed;
}
.glass-preview-description {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 15px;
}
.glass-preview-label {
  display: flex;
  gap: 6px;
  align-items: center;
  font-size: calc(11px * var(--ui-text-scale, 1));
  font-weight: 500;
}
.glass-preview-column .glass-preference {
  margin-top: 24px;
}
.glass-mode-note {
  line-height: 1.8;
  margin-top: 12px;
}
.glass-adjustments {
  min-width: 0;
}
fieldset {
  border: 0;
  min-width: 0;
  margin: 0;
  padding: 0;
}
legend {
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 600;
  margin-bottom: 13px;
}
.glass-presets {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 9px;
}
.glass-presets button {
  position: relative;
  display: flex;
  flex-direction: column;
  align-items: start;
  gap: 8px;
  padding: 13px;
  border: 1px solid var(--line);
  border-radius: 15px;
  background: var(--surface-soft);
  text-align: left;
  min-height: 136px;
}
.glass-presets button.selected {
  border-color: var(--green);
  background: var(--green-soft);
}
.glass-presets strong {
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 600;
}
.glass-presets small {
  color: var(--muted);
  font-size: calc(10px * var(--ui-text-scale, 1));
  line-height: 1.7;
}
.preset-gem {
  width: 29px;
  height: 29px;
  border-radius: 10px;
  background: linear-gradient(145deg, #8fc9cf88, #8eaedb66);
  border: 1px solid #fff9;
  box-shadow:
    inset 1px 1px 2px #fffc,
    0 3px 8px #235b7b1a;
  margin-bottom: 2px;
}
.preset-clear {
  background: linear-gradient(145deg, #e9ffff66, #b9d0de22);
}
.preset-frosted {
  background: linear-gradient(145deg, #e3eff2ee, #b2becddd);
}
.preset-check {
  position: absolute;
  right: 10px;
  top: 12px;
  color: var(--green);
}
.glass-tint-fieldset {
  margin-top: 24px;
}
.glass-tint-note {
  font-size: calc(10px * var(--ui-text-scale, 1));
  line-height: 1.7;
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
  min-height: 39px;
  padding: 7px 11px;
  border: 1px solid var(--line);
  border-radius: 12px;
  font-size: calc(11px * var(--ui-text-scale, 1));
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
.glass-slider-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 22px 24px;
  margin-top: 27px;
}
.glass-slider-heading {
  display: flex;
  gap: 8px;
  align-items: center;
  justify-content: space-between;
}
.glass-slider-heading label {
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 500;
}
.glass-slider-heading output {
  color: var(--green);
  font-size: calc(11px * var(--ui-text-scale, 1));
  font-variant-numeric: tabular-nums;
  font-weight: 600;
}
.glass-slider-control p {
  color: var(--muted);
  font-size: calc(10px * var(--ui-text-scale, 1));
  margin: 7px 0 4px;
  line-height: 1.65;
}
.glass-slider-control input[type="range"] {
  display: block;
  width: 100%;
  min-height: 36px;
  height: 36px;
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
  height: 5px;
  border-radius: 5px;
  background: linear-gradient(
    to right,
    var(--green) var(--range-progress),
    var(--line) var(--range-progress)
  );
}
.glass-slider-control input[type="range"]::-moz-range-track {
  height: 5px;
  border-radius: 5px;
  background: var(--line);
}
.glass-slider-control input[type="range"]::-moz-range-progress {
  height: 5px;
  border-radius: 5px;
  background: var(--green);
}
.glass-slider-control input[type="range"]::-webkit-slider-thumb {
  appearance: none;
  -webkit-appearance: none;
  width: 21px;
  height: 21px;
  border-radius: 50%;
  margin-top: -8px;
  background: var(--surface-solid);
  border: 1px solid var(--line);
  box-shadow: 0 2px 5px #102e4626;
}
.glass-slider-control input[type="range"]::-moz-range-thumb {
  width: 20px;
  height: 20px;
  border-radius: 50%;
  background: var(--surface-solid);
  border: 1px solid var(--line);
  box-shadow: 0 2px 5px #102e4626;
}
.glass-slider-control input[type="range"]:focus-visible {
  outline: 2px solid var(--green);
  outline-offset: 4px;
  border-radius: 6px;
}
.control-unavailable {
  opacity: 0.45;
}
.glass-advanced {
  margin-top: 22px;
  border-top: 1px solid var(--line);
}
.glass-advanced summary {
  display: flex;
  justify-content: space-between;
  align-items: center;
  min-height: 56px;
  gap: 12px;
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 500;
  cursor: pointer;
  list-style: none;
}
.glass-advanced summary::-webkit-details-marker {
  display: none;
}
.glass-advanced summary > span {
  display: flex;
  align-items: center;
  gap: 8px;
}
.glass-advanced .glass-slider-grid {
  margin-top: 4px;
  margin-bottom: 20px;
}
.glass-toggle-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 18px;
  padding: 15px 0;
  border-top: 1px solid var(--line);
  cursor: pointer;
}
.glass-toggle-row strong {
  display: block;
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 500;
}
.glass-toggle-row small {
  display: block;
  color: var(--muted);
  font-size: calc(10px * var(--ui-text-scale, 1));
  line-height: 1.7;
  margin-top: 5px;
}
.glass-toggle-row input {
  appearance: none;
  -webkit-appearance: none;
  flex-shrink: 0;
  width: 39px;
  height: 24px;
  padding: 3px;
  border: 0;
  border-radius: 20px;
  background: var(--line);
  cursor: pointer;
}
.glass-toggle-row input::before {
  content: "";
  display: block;
  width: 18px;
  height: 18px;
  border-radius: 50%;
  background: var(--surface-solid);
  box-shadow: 0 1px 3px #16384f20;
}
.glass-toggle-row input:checked {
  background: var(--green);
}
.glass-toggle-row input:checked::before {
  transform: translateX(15px);
}
.glass-toggle-row input:disabled {
  cursor: default;
  opacity: 0.45;
}
.sr-only {
  position: absolute;
  width: 1px;
  height: 1px;
  padding: 0;
  overflow: hidden;
  clip-path: inset(50%);
  white-space: nowrap;
}
@media (pointer: coarse) {
  .glass-tint-options label {
    min-height: 44px;
  }
  .glass-slider-control input[type="range"] {
    min-height: 44px;
    height: 44px;
  }
  .glass-toggle-row {
    min-height: 64px;
  }
}
@media (prefers-reduced-transparency: reduce) {
  .glass-effect-preview {
    background: var(--surface-solid);
    backdrop-filter: none;
    -webkit-backdrop-filter: none;
  }
}
@media (max-width: 1100px) {
  .glass-settings-layout {
    grid-template-columns: minmax(200px, 0.8fr) minmax(0, 1.4fr);
    gap: 24px;
  }
}
@media (max-width: 800px) {
  .glass-settings-panel {
    padding: 22px;
  }
  .glass-settings-layout {
    grid-template-columns: 1fr;
  }
  .glass-preview-column {
    position: static;
  }
  .glass-preview-scene {
    height: 280px;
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
  .glass-presets {
    grid-template-columns: 1fr;
  }
  .glass-presets button {
    min-height: 0;
    padding: 13px 14px 13px 57px;
    gap: 5px;
  }
  .preset-gem {
    position: absolute;
    left: 14px;
    top: 17px;
  }
  .preset-check {
    top: 16px;
  }
  .glass-slider-grid {
    grid-template-columns: 1fr;
    gap: 16px;
  }
}
</style>
