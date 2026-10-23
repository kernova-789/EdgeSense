<script setup lang="ts">
import { Check, Moon, Palette, Sparkles, Sun, Wind } from "lucide-vue-next";
import { THEMES, themeWallpaper } from "../appearance/themes";
import {
  colorTheme,
  motionPreference,
  setColorTheme,
  setMotionPreference,
} from "../appearance/preferences";
import { setTheme, store } from "../store";
const themeGroups = [
  {
    id: "landscapes",
    label: "场景皮肤",
    themes: THEMES.filter((theme) => theme.landscape),
  },
  {
    id: "balanced",
    label: "经典配色 · 60 / 30 / 10",
    themes: THEMES.filter((theme) => theme.composition === "balanced"),
  },
  {
    id: "basic",
    label: "基础主题",
    themes: THEMES.filter((theme) => !theme.landscape && !theme.composition),
  },
];
</script>

<template>
  <section
    class="glass settings-panel appearance-settings-panel"
    :class="{ 'reduced-motion': motionPreference === 'reduced' }"
    aria-labelledby="appearance-settings-title"
  >
    <div class="section-heading appearance-heading" data-motion-reveal>
      <div>
        <div class="appearance-eyebrow"><Palette :size="14" />APPEARANCE</div>
        <h2 id="appearance-settings-title">让界面，也有你的风格</h2>
        <p class="muted small">选择喜欢的色彩与节奏，自动保存在当前浏览器。</p>
      </div>
      <span class="appearance-saving"><Check :size="14" />即时生效</span>
    </div>

    <fieldset class="appearance-fieldset">
      <legend>主题色彩</legend>
      <p class="appearance-help">
        彩色主题包含玻璃染色；“纯白 /
        纯黑”采用不透明纯色面板，浅深模式分别显示白底黑字与黑底白字。“炭夜蓝紫”为本项目独立适配，配色参考
        One Dark Pro，并非其官方主题。
      </p>
      <p class="appearance-help composition-help">
        带有 60 / 30 / 10
        标识的主题，以安静的背景和清晰的面板承载内容，用少量强调色突出操作。
      </p>
      <section
        v-for="group in themeGroups"
        :key="group.id"
        class="appearance-theme-group"
        :aria-label="group.label"
      >
        <h3 class="appearance-group-title" data-motion-reveal>
          {{ group.label }}
        </h3>
        <div
          class="color-theme-options"
          :class="{ 'balanced-theme-options': group.id === 'balanced' }"
        >
          <button
            v-for="item in group.themes"
            :key="item.id"
            type="button"
            class="color-theme-card"
            :class="{
              selected: colorTheme === item.id,
              'monochrome-theme-card': item.id === 'mono',
              'story-theme-card': !!item.landscape,
              'balanced-theme-card': item.composition === 'balanced',
            }"
            :aria-label="item.name"
            :aria-pressed="colorTheme === item.id"
            :style="{
              '--swatch-a': item.swatches[0],
              '--swatch-b': item.swatches[1],
              '--swatch-c': item.swatches[2],
            }"
            @click="setColorTheme(item.id)"
          >
            <span class="color-theme-scene" aria-hidden="true">
              <template v-if="item.landscape || item.artwork"
                ><img
                  class="story-theme-wallpaper"
                  :src="themeWallpaper(item.id, store.theme)"
                  alt=""
                /><span class="story-theme-caption">{{
                  item.artwork
                    ? "60 / 30 / 10"
                    : item.landscape === "confluence"
                      ? "CONFLUENCE / 汇流成海"
                      : "ASCENT / 步步向上"
                }}</span></template
              >
              <template v-else>
                <span class="scene-orbit" />
                <span class="scene-rail"><i /><i /><i /></span>
                <span class="scene-window"><i /><i /><i /></span>
                <span class="scene-orb" />
              </template>
            </span>
            <span
              v-if="item.composition === 'balanced'"
              class="palette-ratio"
              aria-hidden="true"
              ><i :style="{ background: item[store.theme].background }" /><i
                :style="{ background: item[store.theme].solid }" /><i
                :style="{ background: item[store.theme].accent }"
            /></span>
            <span class="color-theme-name">
              <strong>{{ item.name }}</strong>
              <span class="theme-selection" aria-hidden="true">
                <Check v-if="colorTheme === item.id" :size="12" />
              </span>
            </span>
            <span class="color-theme-description">{{ item.description }}</span>
            <span class="theme-swatches" aria-hidden="true">
              <i
                v-for="(swatch, index) in item.swatches"
                :key="`${item.id}-${index}`"
                :style="{ background: swatch }"
              />
            </span>
          </button>
        </div>
      </section>
    </fieldset>

    <div class="appearance-bottom-row">
      <fieldset class="appearance-fieldset appearance-mode-fieldset">
        <legend data-motion-reveal>显示模式</legend>
        <p class="appearance-help">为白天与夜间，选择舒适的明暗。</p>
        <div class="appearance-modes">
          <button
            type="button"
            :class="{ selected: store.theme === 'light' }"
            :aria-pressed="store.theme === 'light'"
            @click="setTheme('light')"
          >
            <Sun :size="18" /><span>浅色模式</span>
            <Check
              v-if="store.theme === 'light'"
              class="option-check"
              :size="15"
            />
          </button>
          <button
            type="button"
            :class="{ selected: store.theme === 'dark' }"
            :aria-pressed="store.theme === 'dark'"
            @click="setTheme('dark')"
          >
            <Moon :size="18" /><span>深色模式</span>
            <Check
              v-if="store.theme === 'dark'"
              class="option-check"
              :size="15"
            />
          </button>
        </div>
      </fieldset>

      <fieldset class="appearance-fieldset appearance-motion-fieldset">
        <legend data-motion-reveal>界面动效</legend>
        <p class="appearance-help">跟随操作的轻盈反馈，或更安静的显示。</p>
        <div class="appearance-motion-options">
          <button
            type="button"
            :class="{ selected: motionPreference === 'full' }"
            :aria-pressed="motionPreference === 'full'"
            @click="setMotionPreference('full')"
          >
            <Sparkles :size="19" />
            <span
              ><strong>灵动效果</strong><small>柔和入场与流畅交互</small></span
            >
            <Check
              v-if="motionPreference === 'full'"
              class="option-check"
              :size="15"
            />
          </button>
          <button
            type="button"
            :class="{ selected: motionPreference === 'reduced' }"
            :aria-pressed="motionPreference === 'reduced'"
            @click="setMotionPreference('reduced')"
          >
            <Wind :size="19" />
            <span
              ><strong>简洁动效</strong><small>减少位移与持续动画</small></span
            >
            <Check
              v-if="motionPreference === 'reduced'"
              class="option-check"
              :size="15"
            />
          </button>
        </div>
        <p class="appearance-motion-note">
          系统开启“减少动态效果”时，优先遵循系统设置。
        </p>
      </fieldset>
    </div>
  </section>
</template>

<style scoped>
.appearance-settings-panel {
  grid-column: 1 / -1;
  min-width: 0;
}
.appearance-heading {
  gap: 16px;
  margin-bottom: 28px;
}
.appearance-heading h2 {
  margin-bottom: 7px;
}
.appearance-eyebrow {
  display: flex;
  align-items: center;
  gap: 7px;
  margin-bottom: 9px;
  color: var(--green);
  font-size: calc(10px * var(--ui-text-scale, 1));
  font-weight: 650;
  letter-spacing: 0.13em;
}
.appearance-saving {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  flex-shrink: 0;
  padding: 7px 10px;
  border-radius: 100px;
  background: var(--green-soft);
  color: var(--green);
  font-size: calc(11px * var(--ui-text-scale, 1));
}
.appearance-fieldset {
  min-width: 0;
  margin: 0;
  padding: 0;
  border: 0;
}
.appearance-fieldset legend {
  padding: 0;
  color: var(--text);
  font-size: calc(13px * var(--ui-text-scale, 1));
  font-weight: 600;
}
.appearance-help {
  margin: 7px 0 14px;
  color: var(--muted);
  font-size: calc(11px * var(--ui-text-scale, 1));
  line-height: 1.7;
}
.color-theme-options {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 12px;
}
.color-theme-card {
  position: relative;
  min-width: 0;
  padding: 7px 7px 12px;
  text-align: left;
  border: 1px solid var(--line);
  border-radius: 17px;
  background: var(--surface-soft);
  color: var(--text);
  transition:
    transform 180ms ease,
    border-color 180ms ease,
    box-shadow 180ms ease;
}
.color-theme-card.selected {
  border-color: var(--green);
  box-shadow:
    0 0 0 1px var(--green),
    0 5px 18px color-mix(in srgb, var(--green) 9%, transparent);
}
.color-theme-scene {
  position: relative;
  display: block;
  height: 78px;
  overflow: hidden;
  border-radius: 11px;
  background: linear-gradient(140deg, var(--swatch-a), var(--swatch-b));
}
.scene-orbit {
  position: absolute;
  width: 150px;
  height: 150px;
  top: -108px;
  right: -35px;
  border: 27px solid color-mix(in srgb, var(--swatch-c) 45%, transparent);
  border-radius: 50%;
  transform: rotate(-25deg);
}
.scene-rail {
  position: absolute;
  left: 10px;
  top: 12px;
  bottom: 12px;
  width: 12px;
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 6px;
  padding-top: 9px;
  border-radius: 7px;
  border: 1px solid #ffffff6b;
  background: #ffffff38;
  box-shadow: 1px 2px 8px #1523330a;
}
.scene-rail i {
  width: 4px;
  height: 4px;
  border-radius: 1px;
  background: #ffffffae;
}
.scene-window {
  position: absolute;
  top: 14px;
  left: 30px;
  right: 14px;
  height: 20px;
  display: flex;
  gap: 4px;
  align-items: center;
  padding-left: 8px;
  border: 1px solid #ffffff73;
  border-radius: 7px;
  background: linear-gradient(135deg, #ffffff80, #ffffff23);
}
.scene-window i {
  width: 3px;
  height: 3px;
  border-radius: 50%;
  background: #ffffffbf;
}
.scene-orb {
  position: absolute;
  width: 37px;
  height: 37px;
  right: 21px;
  bottom: -5px;
  border-radius: 14px;
  transform: rotate(-18deg);
  background: linear-gradient(140deg, #ffffff9c, var(--swatch-c));
  border: 1px solid #ffffff79;
  box-shadow:
    inset 1px 1px 5px #ffffff77,
    0 4px 12px #162d4321;
}
.color-theme-name {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 5px;
  padding: 11px 4px 0;
}
.color-theme-name strong {
  min-width: 0;
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 600;
}
.theme-selection {
  display: grid;
  place-items: center;
  flex-shrink: 0;
  width: 17px;
  height: 17px;
  border: 1px solid var(--line);
  border-radius: 50%;
}
.selected .theme-selection {
  background: var(--green);
  color: var(--surface-solid);
  border-color: transparent;
}
.color-theme-description {
  display: block;
  min-height: 32px;
  margin: 6px 4px 10px;
  color: var(--muted);
  font-size: calc(10px * var(--ui-text-scale, 1));
  line-height: 1.6;
}
.theme-swatches {
  display: flex;
  gap: 4px;
  margin: 0 4px;
}
.theme-swatches i {
  display: block;
  width: 18px;
  height: 5px;
  border-radius: 4px;
}
.monochrome-theme-card .color-theme-scene {
  background: #ffffff;
  border: 1px solid #888888;
}
.monochrome-theme-card .color-theme-scene::after {
  position: absolute;
  content: "";
  inset: 0 0 0 50%;
  background: #000000;
}
.monochrome-theme-card .color-theme-scene > * {
  display: none;
}
.monochrome-theme-card .theme-swatches i {
  border: 1px solid #888888;
}
.appearance-bottom-row {
  display: grid;
  grid-template-columns: 0.8fr 1.2fr;
  gap: 28px;
  margin-top: 26px;
  padding-top: 24px;
  border-top: 1px solid var(--line);
}
.appearance-modes,
.appearance-motion-options {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 10px;
}
.appearance-modes button,
.appearance-motion-options button {
  position: relative;
  display: flex;
  align-items: center;
  gap: 9px;
  min-width: 0;
  min-height: 58px;
  padding: 13px;
  border: 1px solid var(--line);
  border-radius: 13px;
  color: var(--muted);
  background: var(--surface-soft);
  text-align: left;
  font-size: calc(12px * var(--ui-text-scale, 1));
  transition:
    border-color 180ms ease,
    background-color 180ms ease,
    transform 180ms ease;
}
.appearance-modes button.selected,
.appearance-motion-options button.selected {
  color: var(--green);
  border-color: color-mix(in srgb, var(--green) 65%, transparent);
  background: var(--green-soft);
}
.appearance-modes button > svg,
.appearance-motion-options button > svg {
  flex-shrink: 0;
}
.appearance-modes .option-check,
.appearance-motion-options .option-check {
  margin-left: auto;
}
.appearance-motion-options button {
  min-height: 66px;
  gap: 10px;
}
.appearance-motion-options strong {
  display: block;
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 600;
}
.appearance-motion-options small {
  display: block;
  margin-top: 5px;
  color: var(--muted);
  font-size: calc(10px * var(--ui-text-scale, 1));
  line-height: 1.5;
}
.appearance-motion-note {
  margin: 10px 0 0;
  color: var(--muted);
  font-size: calc(10px * var(--ui-text-scale, 1));
  line-height: 1.7;
}
.appearance-settings-panel button:focus-visible {
  outline: 3px solid var(--green);
  outline-offset: 4px;
}
@media (hover: hover) {
  .color-theme-card:hover {
    transform: translateY(-3px);
    border-color: var(--green);
  }
  .appearance-modes button:hover,
  .appearance-motion-options button:hover {
    border-color: var(--green);
  }
}
.appearance-settings-panel button:active {
  transform: scale(0.98);
}
.reduced-motion button {
  transition: none;
}
.reduced-motion button:hover,
.reduced-motion button:active {
  transform: none;
}
@media (max-width: 1280px) {
  .color-theme-scene {
    height: 84px;
  }
  .color-theme-description {
    min-height: auto;
  }
  .appearance-bottom-row {
    grid-template-columns: 1fr;
    gap: 22px;
  }
}
@media (max-width: 720px) {
  .appearance-heading {
    align-items: flex-start;
    gap: 8px;
  }
  .appearance-saving {
    padding: 6px 8px;
    font-size: calc(10px * var(--ui-text-scale, 1));
  }
  .appearance-heading h2 {
    font-size: calc(18px * var(--ui-text-scale, 1));
  }
  .appearance-heading p {
    max-width: 235px;
    line-height: 1.7;
  }
  .color-theme-options {
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 10px;
  }
  .color-theme-scene {
    height: 78px;
  }
  .appearance-motion-options button {
    padding: 12px 10px;
    gap: 7px;
  }
  .appearance-motion-options .option-check {
    position: absolute;
    right: 8px;
    top: 8px;
    width: 12px;
  }
}
@media (prefers-reduced-motion: reduce) {
  .appearance-settings-panel button {
    transition: none;
  }
  .appearance-settings-panel button:hover,
  .appearance-settings-panel button:active {
    transform: none;
  }
}
</style>
