<script setup lang="ts">
import { ArrowDownUp, Maximize2, Minimize2, PanelTop } from "lucide-vue-next";
import { toolbarMode, setToolbarMode } from "../appearance/toolbar";
import { vSelectionRail } from "../appearance/selectionRail";

const options = [
  { value: "auto", label: "随滚动变化", icon: ArrowDownUp },
  { value: "expanded", label: "固定展开", icon: Maximize2 },
  { value: "compact", label: "固定缩小", icon: Minimize2 },
] as const;
</script>

<template>
  <section
    class="glass settings-panel toolbar-settings"
    aria-labelledby="toolbar-settings-title"
  >
    <div class="section-heading" data-motion-reveal>
      <div>
        <h2 id="toolbar-settings-title"><PanelTop :size="19" />顶部工具栏</h2>
        <p class="small muted">选择顶栏的显示方式，即时生效并保存在当前浏览器。</p>
      </div>
    </div>
    <div
      class="segmented toolbar-mode-options"
      role="group"
      aria-label="顶部工具栏显示方式"
      v-selection-rail="{ value: toolbarMode, selector: 'button.selected' }"
    >
      <button
        v-for="option in options"
        :key="option.value"
        type="button"
        :class="{ selected: toolbarMode === option.value }"
        :aria-pressed="toolbarMode === option.value"
        @click="setToolbarMode(option.value)"
      >
        <component :is="option.icon" :size="17" /><span>{{ option.label }}</span>
      </button>
    </div>
    <p class="small muted toolbar-mode-help">
      随滚动变化：向下滚动收起，向上滚动展开；固定模式始终保持所选尺寸。
    </p>
  </section>
</template>

<style scoped>
.toolbar-settings {
  grid-column: 1 / -1;
  min-width: 0;
}
.toolbar-settings h2 {
  display: flex;
  align-items: center;
  gap: 8px;
}
.toolbar-settings .section-heading p {
  margin-top: 8px;
  line-height: 1.7;
}
.toolbar-mode-options {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  width: 100%;
  max-width: 600px;
}
.toolbar-mode-options button {
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 7px;
  min-width: 0;
  min-height: 48px;
  padding: 10px 8px;
  line-height: 1.5;
}
.toolbar-mode-options button svg {
  flex-shrink: 0;
}
.toolbar-mode-help {
  margin-top: 14px;
  line-height: 1.8;
}
@media (max-width: 720px) {
  .toolbar-mode-options button {
    flex-direction: column;
    gap: 5px;
    padding: 9px 3px;
    font-size: calc(11px * var(--ui-text-scale, 1));
  }
}
</style>
