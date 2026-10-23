<script setup lang="ts">
import { computed, useId } from "vue";
const props = withDefaults(
  defineProps<{
    compact?: boolean;
    warning?: boolean;
    variant?: number;
    range?: string;
    phase?: number;
  }>(),
  { compact: false, variant: 0, range: "1h", phase: 0 },
);
const gradientId = `trend-fill-${useId()}`;
const samples = computed(() =>
  Array.from({ length: props.compact ? 32 : 100 }, (_, i) => {
    const x = (i / (props.compact ? 31 : 99)) * 800;
    const shift = props.range === "24h" ? 5 : props.range === "6h" ? 3 : 1;
    const wave =
      Math.sin(i * 0.37 + props.variant + props.phase * 0.06) * 13 +
      Math.sin(i * 1.64) * 5 +
      Math.cos(i * 0.73 * shift) * 6;
    const spike = props.warning && i > 70 ? (i - 70) * 1.3 : 0;
    return { x, y: 110 + wave - spike - props.variant * 9 };
  }),
);
// A monotone curve passes through every sample without introducing new peaks.
const linePath = computed(() => {
  const values = samples.value;
  const slopes = values.slice(1).map((point, index) => {
    const previous = values[index]!;
    return (point.y - previous.y) / (point.x - previous.x);
  });
  const tangents = values.map((_, index) => {
    if (index === 0) return slopes[0]!;
    if (index === values.length - 1) return slopes[slopes.length - 1]!;
    const before = slopes[index - 1]!;
    const after = slopes[index]!;
    return before * after <= 0 ? 0 : (2 * before * after) / (before + after);
  });
  return values.reduce((path, point, index) => {
    if (index === 0) return `M ${point.x},${point.y}`;
    const previous = values[index - 1]!;
    const step = (point.x - previous.x) / 3;
    return `${path} C ${previous.x + step},${previous.y + tangents[index - 1]! * step} ${point.x - step},${point.y - tangents[index]! * step} ${point.x},${point.y}`;
  }, "");
});
const areaPath = computed(() => `${linePath.value} L 800,180 L 0,180 Z`);
const endpoint = computed(() => samples.value[samples.value.length - 1]!);
const markerPath = computed(
  () => `M ${endpoint.value.x},${endpoint.value.y} h .001`,
);
</script>
<template>
  <div class="trend-chart" :class="{ compact, 'is-warning': warning }">
    <div v-if="!compact" class="chart-y" aria-hidden="true">
      <small class="chart-unit">m/s²</small>
      <span>39.2</span><span>29.4</span><span>19.6</span><span>9.8</span
      ><span>0.0</span>
    </div>
    <svg
      viewBox="-8 0 816 180"
      preserveAspectRatio="none"
      role="img"
      :aria-label="`${range} 模拟振动趋势图`"
    >
      <defs>
        <linearGradient :id="gradientId" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stop-color="currentColor" stop-opacity=".22" />
          <stop offset="65%" stop-color="currentColor" stop-opacity=".06" />
          <stop offset="100%" stop-color="currentColor" stop-opacity="0" />
        </linearGradient>
      </defs>
      <g v-if="!compact" class="chart-grid" aria-hidden="true">
        <line
          v-for="y in [10, 50, 90, 130, 170]"
          :key="y"
          x1="0"
          :y1="y"
          x2="800"
          :y2="y"
        />
        <line
          v-for="x in [200, 400, 600]"
          :key="`vertical-${x}`"
          class="chart-grid-vertical"
          :x1="x"
          y1="10"
          :x2="x"
          y2="170"
        />
      </g>
      <path :d="areaPath" :fill="`url(#${gradientId})`" />
      <path
        v-if="!compact"
        class="chart-line-aura"
        :d="linePath"
        fill="none"
        stroke="currentColor"
        stroke-width="7"
        stroke-linecap="round"
        vector-effect="non-scaling-stroke"
      />
      <path
        :d="linePath"
        fill="none"
        stroke="currentColor"
        :stroke-width="compact ? 2.4 : 2.2"
        stroke-linecap="round"
        stroke-linejoin="round"
        vector-effect="non-scaling-stroke"
      />
      <g
        class="chart-endpoint"
        fill="none"
        stroke-linecap="round"
        aria-hidden="true"
      >
        <path
          v-if="!compact"
          :d="markerPath"
          stroke="currentColor"
          stroke-width="16"
          opacity=".13"
          vector-effect="non-scaling-stroke"
        />
        <path
          :d="markerPath"
          stroke="var(--surface-solid)"
          :stroke-width="compact ? 7.4 : 9.2"
          vector-effect="non-scaling-stroke"
        />
        <path
          :d="markerPath"
          stroke="currentColor"
          :stroke-width="compact ? 5.6 : 7.4"
          vector-effect="non-scaling-stroke"
        />
      </g>
    </svg>
    <div v-if="!compact" class="chart-x" aria-hidden="true">
      <span>{{
        range === "24h"
          ? "24 小时前"
          : range === "6h"
            ? "6 小时前"
            : "60 分钟前"
      }}</span
      ><span>{{
        range === "24h"
          ? "18 小时前"
          : range === "6h"
            ? "4.5 小时前"
            : "45 分钟前"
      }}</span
      ><span>{{
        range === "24h"
          ? "12 小时前"
          : range === "6h"
            ? "3 小时前"
            : "30 分钟前"
      }}</span
      ><span>{{
        range === "24h"
          ? "6 小时前"
          : range === "6h"
            ? "1.5 小时前"
            : "15 分钟前"
      }}</span
      ><span>现在</span>
    </div>
  </div>
</template>

<style scoped>
.trend-chart {
  min-width: 0;
  padding: 0 0 27px 32px;
  isolation: isolate;
}
.trend-chart.is-warning {
  color: var(--amber);
}
.trend-chart > svg {
  display: block;
  overflow: visible;
}
.chart-grid line {
  stroke-dasharray: 2 6;
  opacity: 0.8;
}
.chart-grid .chart-grid-vertical {
  stroke-dasharray: 2 8;
  opacity: 0.35;
}
.chart-line-aura {
  opacity: 0.055;
}
.chart-y,
.chart-x {
  color: var(--muted);
  font-size: calc(9px * var(--ui-text-scale, 1));
  font-variant-numeric: tabular-nums;
  letter-spacing: 0.01em;
  opacity: 0.8;
}
.chart-y {
  top: 4px;
  bottom: 34px;
}
.chart-unit {
  position: absolute;
  left: 0;
  top: -17px;
  color: var(--faint);
  font-size: calc(8px * var(--ui-text-scale, 1));
  font-weight: 500;
}
.chart-x {
  left: 34px;
  right: 3px;
  gap: 5px;
}
.chart-x span {
  white-space: nowrap;
}
.chart-x span:last-child {
  color: var(--text);
  font-weight: 550;
}
.trend-chart.compact {
  padding: 0;
}
/* Non-scaling round caps keep the marker circular at every chart aspect ratio. */
@media (max-width: 480px) {
  .chart-x span:nth-child(2),
  .chart-x span:nth-child(4) {
    display: none;
  }
}
</style>
