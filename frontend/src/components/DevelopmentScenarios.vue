<script setup lang="ts">
import { ref } from "vue";
import { isMock } from "../store";
import { SCENARIOS, scenario } from "../dev/scenarios";
const available = import.meta.env.DEV && isMock;
const selected = ref<string>(scenario);
function apply() {
  const url = new URL(location.href);
  if (selected.value) url.searchParams.set("scenario", selected.value);
  else url.searchParams.delete("scenario");
  location.assign(url.href);
}
</script>
<template>
  <section v-if="available" class="glass settings-panel development-scenarios">
    <h2>开发场景验证</h2>
    <p class="muted">
      固定模拟场景，仅开发模式提供。切换会重新加载页面；场景不会覆盖已保存的日常演示配置。
    </p>
    <form class="scenario-controls" @submit.prevent="apply">
      <label class="scenario-field">
        <span>验证场景</span>
        <select v-model="selected" aria-label="开发验证场景">
          <option value="">日常演示</option>
          <option v-for="item in SCENARIOS" :key="item[0]" :value="item[0]">
            {{ item[1] }}
          </option>
        </select>
      </label>
      <button type="submit" class="button secondary">应用验证场景</button>
    </form>
    <p class="small muted">失败场景按当前页面会话首次触发；重新加载可复现。</p>
  </section>
</template>

<style scoped>
.scenario-controls {
  display: flex;
  flex-wrap: wrap;
  align-items: flex-end;
  gap: 16px;
  margin-block: 20px;
}
.scenario-field {
  display: grid;
  gap: 10px;
  flex: 1 1 240px;
  min-width: 0;
  font-size: calc(13px * var(--ui-text-scale, 1));
  line-height: 1.6;
}
.scenario-field select {
  min-width: 0;
  min-height: 44px;
}
.scenario-controls > button {
  min-height: 44px;
  white-space: normal;
}
.development-scenarios > p:last-child {
  margin-bottom: 0;
}
</style>
