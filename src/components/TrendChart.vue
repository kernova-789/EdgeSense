<script setup lang="ts">
import { computed } from "vue";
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
const points = computed(() =>
  Array.from({ length: props.compact ? 32 : 100 }, (_, i) => {
    const x = (i / (props.compact ? 31 : 99)) * 800;
    const shift = props.range === "24h" ? 5 : props.range === "6h" ? 3 : 1;
    const wave =
      Math.sin(i * 0.37 + props.variant + props.phase * 0.06) * 13 +
      Math.sin(i * 1.64) * 5 +
      Math.cos(i * 0.73 * shift) * 6;
    const spike = props.warning && i > 70 ? (i - 70) * 1.3 : 0;
    return `${x.toFixed(1)},${(110 + wave - spike - props.variant * 9).toFixed(1)}`;
  }).join(" "),
);
</script>
<template>
  <div class="trend-chart" :class="{ compact }">
    <div v-if="!compact" class="chart-y">
      <span>4.0</span><span>3.0</span><span>2.0</span><span>1.0</span
      ><span>0.0</span>
    </div>
    <svg
      viewBox="0 0 800 180"
      preserveAspectRatio="none"
      role="img"
      :aria-label="`${range} 模拟振动趋势图`"
    >
      <defs>
        <linearGradient
          :id="`fill-${variant}-${compact}`"
          x1="0"
          y1="0"
          x2="0"
          y2="1"
        >
          <stop offset="0%" stop-color="currentColor" stop-opacity=".16" />
          <stop offset="100%" stop-color="currentColor" stop-opacity="0" />
        </linearGradient>
      </defs>
      <g v-if="!compact" class="chart-grid">
        <line
          v-for="y in [10, 50, 90, 130, 170]"
          :key="y"
          x1="0"
          :y1="y"
          x2="800"
          :y2="y"
        />
      </g>
      <polygon
        :points="`0,180 ${points} 800,180`"
        :fill="`url(#fill-${variant}-${compact})`"
      />
      <polyline
        :points="points"
        fill="none"
        :stroke="warning ? 'var(--amber)' : 'currentColor'"
        :stroke-width="compact ? 3 : 2.5"
        stroke-linecap="round"
        stroke-linejoin="round"
        vector-effect="non-scaling-stroke"
      />
    </svg>
    <div v-if="!compact" class="chart-x">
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
