<script setup lang="ts">
import { computed, ref } from "vue";
import { RefreshCw, Search, History, TrendingUp, Activity } from "lucide-vue-next";
import SignalChart from "./SignalChart.vue";
import StatusBadge from "./StatusBadge.vue";
import { getFeatureDefinitions, type FeatureDefinition } from "../telemetry/iio";
import type { SensorTelemetry } from "../telemetry/types";
import { formatNumber, formatRelativeAge, formatTime } from "../utils/format";

const props = defineProps<{
  telemetry: SensorTelemetry;
  operationBusy: boolean;
}>();

const emit = defineEmits<{
  captureFeature: [];
  openHistory: [dataType: string];
}>();

const search = ref("");
const activeGroup = ref("全部");
const expandedTrendKey = ref<string | null>("temp");

const defs = computed(() => getFeatureDefinitions(props.telemetry.model));

const groups = computed(() => {
  const seen = new Set<string>(["全部"]);
  for (const def of defs.value) seen.add(def.group);
  return [...seen];
});

const filteredDefs = computed(() => {
  const q = search.value.trim().toLowerCase();
  return defs.value.filter((d) => {
    if (activeGroup.value !== "全部" && d.group !== activeGroup.value) return false;
    if (!q) return true;
    return (
      d.label.toLowerCase().includes(q) ||
      d.key.toLowerCase().includes(q) ||
      d.group.toLowerCase().includes(q)
    );
  });
});

const groupedDefs = computed(() => {
  const map = new Map<string, FeatureDefinition[]>();
  for (const d of filteredDefs.value) {
    const arr = map.get(d.group) ?? [];
    arr.push(d);
    map.set(d.group, arr);
  }
  return [...map.entries()];
});

const canManualFeature = computed(
  () =>
    props.telemetry.serviceCapabilities.featureCapture &&
    props.telemetry.deviceCapabilities.featureCapture.available &&
    props.telemetry.online,
);

const historyTimestamps = computed(() =>
  props.telemetry.features.map((f) => Date.parse(f.at)),
);

const selectedDef = computed(
  () => defs.value.find((d) => d.key === expandedTrendKey.value) ?? defs.value[0] ?? null,
);

const selectedTrendSeries = computed(() => {
  const def = selectedDef.value;
  if (!def) return [];
  const values = props.telemetry.features.map((sample) => {
    const v = sample.values[def.key];
    return typeof v === "number" && Number.isFinite(v) ? v : NaN;
  });
  return [{ name: def.label, color: "var(--signal-1)", values }];
});

function currentValue(key: string): number | null {
  const latest = props.telemetry.latestValues[key]?.value;
  if (typeof latest === "number" && Number.isFinite(latest)) return latest;
  const fromHist = props.telemetry.features.at(-1)?.values[key];
  return typeof fromHist === "number" && Number.isFinite(fromHist) ? fromHist : null;
}

function rawMeta(key: string): string {
  const item = props.telemetry.latestValues[key];
  if (!item) return "";
  if (item.error) return `错误: ${item.error.message}`;
  const parts: string[] = [];
  if (item.raw !== null) parts.push(`raw=${item.raw}`);
  if (item.scale !== null) parts.push(`scale=${item.scale}`);
  return parts.join(" · ");
}
</script>

<template>
  <div class="feature-panel">
    <!-- Top toolbar -->
    <div class="card toolbar-card">
      <div class="row-between" style="flex-wrap: wrap; gap: 12px">
        <div class="meta-pills">
          <StatusBadge :tone="telemetry.featureMeta.fresh ? 'ok' : 'warn'" dot>
            {{ telemetry.featureMeta.fresh ? "特征新鲜有效" : "等待特征刷新" }}
          </StatusBadge>
          <span class="meta-text">
            最新样本：<strong>{{ formatTime(telemetry.featureMeta.at) }}</strong>
            （{{ formatRelativeAge(telemetry.featureMeta.sampleAgeMs) }}）
          </span>
          <span class="meta-text">
            本页趋势缓存：<strong>{{ telemetry.features.length }}</strong> / 120 点
          </span>
        </div>

        <button
          type="button"
          class="btn btn-primary"
          :disabled="!canManualFeature || operationBusy"
          :title="
            canManualFeature
              ? '发送 POST feature/sensor_feature_capture=1 立即抓拍一次特征快照'
              : '当前服务未开启手动特征采集或传感器离线'
          "
          @click="emit('captureFeature')"
        >
          <RefreshCw :size="15" :class="{ spin: operationBusy }" />
          {{ operationBusy ? "采集中…" : "手动抓拍一次特征" }}
        </button>
      </div>

      <div class="filter-bar">
        <div class="search-box">
          <Search :size="15" class="search-icon" />
          <input
            v-model="search"
            type="search"
            class="input search-input"
            placeholder="搜索特征名称或键名（如 速度、峭度、dB、temp）…"
          />
        </div>
        <div class="group-pills" role="tablist" aria-label="特征分组">
          <button
            v-for="grp in groups"
            :key="grp"
            type="button"
            class="pill-btn"
            :class="{ active: activeGroup === grp }"
            @click="activeGroup = grp"
          >
            {{ grp }}
          </button>
        </div>
      </div>
    </div>

    <!-- Focused live rolling trend chart -->
    <div v-if="selectedDef" class="card trend-card">
      <div class="card-header">
        <div>
          <h3 class="card-title">
            <TrendingUp :size="16" />
            实时滚动趋势 · {{ selectedDef.label }}
          </h3>
          <p class="card-subtitle">
            键名 <code>{{ selectedDef.key }}</code> · 分组 {{ selectedDef.group }} · 单位
            {{ selectedDef.unit || "无量纲" }}（实时随 1s 轮询自动累积最多 120 点）
          </p>
        </div>
        <div class="row-actions">
          <span class="big-reading mono">
            {{ formatNumber(currentValue(selectedDef.key), 3) }}
            <small>{{ selectedDef.unit }}</small>
          </span>
          <button
            v-if="telemetry.serviceCapabilities.historyStorage"
            type="button"
            class="btn btn-secondary btn-sm"
            @click="emit('openHistory', selectedDef.key)"
          >
            <History :size="14" />
            查看历史回放
          </button>
        </div>
      </div>
      <div class="card-body">
        <SignalChart
          :series="selectedTrendSeries"
          :timestamps="historyTimestamps"
          mode="history"
          :unit="selectedDef.unit"
          :height="210"
          :empty-text="
            telemetry.features.length < 2
              ? '正在累积实时特征采样点（至少需要 2 个不同时间戳点绘制趋势）…'
              : '当前特征暂无有效数值'
          "
        />
      </div>
    </div>

    <!-- Grouped feature cards -->
    <div v-for="[groupName, items] in groupedDefs" :key="groupName" class="feature-group">
      <div class="group-heading">
        <Activity :size="14" />
        <span>{{ groupName }}</span>
        <span class="group-count">{{ items.length }} 项</span>
      </div>
      <div class="feature-grid">
        <div
          v-for="def in items"
          :key="def.key"
          class="feature-tile"
          :class="{ selected: expandedTrendKey === def.key }"
          @click="expandedTrendKey = def.key"
        >
          <div class="tile-top">
            <span class="tile-label">{{ def.label }}</span>
            <button
              v-if="telemetry.serviceCapabilities.historyStorage"
              type="button"
              class="tile-hist-btn"
              title="跳转到 Replay 历史回放查看此特征"
              @click.stop="emit('openHistory', def.key)"
            >
              <History :size="13" />
            </button>
          </div>
          <div class="tile-value mono">
            <template v-if="currentValue(def.key) !== null">
              {{ formatNumber(currentValue(def.key), def.unit === "%" || def.unit === "Hz" ? 1 : 3) }}
              <span class="tile-unit">{{ def.unit }}</span>
            </template>
            <template
              v-else-if="
                telemetry.latestValues[def.key]?.error?.code === 'unit_unconfirmed' &&
                telemetry.latestValues[def.key]?.raw !== null
              "
            >
              {{ telemetry.latestValues[def.key]?.raw }}
              <span class="tile-unit">raw · 待标定</span>
            </template>
            <template v-else>
              —
              <span class="tile-unit">{{ def.unit }}</span>
            </template>
          </div>
          <div class="tile-foot">
            <span class="tile-key mono">{{ def.key }}</span>
            <span v-if="rawMeta(def.key)" class="tile-raw mono" :title="rawMeta(def.key)">
              {{ rawMeta(def.key) }}
            </span>
          </div>
        </div>
      </div>
    </div>

    <div v-if="groupedDefs.length === 0" class="empty-state card">
      未找到匹配“{{ search }}”的特征项。
    </div>
  </div>
</template>

<style scoped>
.feature-panel {
  display: flex;
  flex-direction: column;
  gap: 16px;
}
.toolbar-card {
  padding: 14px 16px;
  display: flex;
  flex-direction: column;
  gap: 12px;
}
.meta-pills {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 10px 14px;
}
.meta-text {
  font-size: 13px;
  color: var(--muted);
}
.meta-text strong {
  color: var(--text);
  font-weight: 600;
}
.filter-bar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 10px;
}
.search-box {
  position: relative;
  min-width: 240px;
  flex: 1;
  max-width: 360px;
}
.search-icon {
  position: absolute;
  left: 10px;
  top: 50%;
  transform: translateY(-50%);
  color: var(--muted);
  pointer-events: none;
}
.search-input {
  padding-left: 32px;
  width: 100%;
}
.group-pills {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}
.pill-btn {
  padding: 5px 11px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  color: var(--text-secondary);
  font-size: 12px;
  font-weight: 500;
  cursor: pointer;
}
.pill-btn:hover {
  background: var(--bg-hover);
  color: var(--text);
}
.pill-btn.active {
  background: var(--accent-soft);
  border-color: var(--accent-border);
  color: var(--accent);
  font-weight: 600;
}
.row-actions {
  display: flex;
  align-items: center;
  gap: 12px;
}
.big-reading {
  font-size: 20px;
  font-weight: 700;
  color: var(--text);
}
.big-reading small {
  font-size: 12px;
  font-weight: 500;
  color: var(--muted);
  margin-left: 2px;
}
.feature-group {
  display: flex;
  flex-direction: column;
  gap: 10px;
}
.group-heading {
  display: flex;
  align-items: center;
  gap: 6px;
  font-size: 13px;
  font-weight: 650;
  color: var(--text-secondary);
  padding: 0 2px;
}
.group-count {
  font-size: 11px;
  font-weight: 500;
  color: var(--muted);
  padding: 1px 7px;
  border-radius: 999px;
  background: var(--neutral-soft);
}
.feature-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(220px, 1fr));
  gap: 10px;
}
.feature-tile {
  padding: 12px 14px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-surface);
  cursor: pointer;
  display: flex;
  flex-direction: column;
  gap: 6px;
  transition: border-color 140ms ease, background 140ms ease;
}
.feature-tile:hover {
  border-color: var(--border-strong);
  background: var(--bg-hover);
}
.feature-tile.selected {
  border-color: var(--accent);
  background: var(--accent-soft);
}
.tile-top {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}
.tile-label {
  font-size: 13px;
  font-weight: 600;
  color: var(--text);
}
.tile-hist-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 24px;
  height: 24px;
  border-radius: 6px;
  border: 1px solid transparent;
  background: transparent;
  color: var(--muted);
  cursor: pointer;
}
.tile-hist-btn:hover {
  background: var(--bg-surface);
  border-color: var(--border);
  color: var(--accent);
}
.tile-value {
  font-size: 20px;
  font-weight: 700;
  color: var(--text);
  line-height: 1.2;
}
.tile-unit {
  font-size: 12px;
  font-weight: 500;
  color: var(--muted);
  margin-left: 3px;
}
.tile-foot {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  font-size: 11px;
  color: var(--muted);
}
.tile-key,
.tile-raw {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}
.spin {
  animation: es-spin 1s linear infinite;
}
@keyframes es-spin {
  from {
    transform: rotate(0deg);
  }
  to {
    transform: rotate(360deg);
  }
}
</style>
