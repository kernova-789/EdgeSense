<script setup lang="ts">
import { computed } from "vue";
import type { VibrationEvaluation } from "../api/types";
import StatusBadge from "./StatusBadge.vue";
import {
  formatNumber,
  metricLabel,
  zoneDescription,
  zoneTone,
} from "../utils/format";

const props = defineProps<{
  evaluation: VibrationEvaluation;
  compact?: boolean;
}>();

const scaleMax = computed(() => {
  const [b1, b2, b3] = props.evaluation.boundariesMmS;
  const maxBound = Math.max(b3 * 1.35, b2 * 1.6, b1 * 2, 1);
  const measured = props.evaluation.velocityMmS ?? 0;
  return Math.max(maxBound, measured * 1.15);
});

const segments = computed(() => {
  const [ab, bc, cd] = props.evaluation.boundariesMmS;
  const max = scaleMax.value;
  const pA = Math.min(100, (ab / max) * 100);
  const pB = Math.min(100 - pA, ((bc - ab) / max) * 100);
  const pC = Math.min(100 - pA - pB, ((cd - bc) / max) * 100);
  const pD = Math.max(0, 100 - pA - pB - pC);
  return { pA, pB, pC, pD, ab, bc, cd };
});

const markerPercent = computed(() => {
  const v = props.evaluation.velocityMmS;
  if (v === null || !Number.isFinite(v)) return null;
  return Math.max(1, Math.min(99, (v / scaleMax.value) * 100));
});
</script>

<template>
  <div class="zone-card" :class="{ 'zone-compact': compact }">
    <div class="zone-head">
      <div class="zone-title-wrap">
        <span class="zone-std">{{ evaluation.standard }}</span>
        <span class="zone-meta">
          {{ metricLabel(evaluation.channel) }} · {{ evaluation.lowHz }}–{{ evaluation.highHz }} Hz ·
          {{ evaluation.group }} / {{ evaluation.support }}
        </span>
      </div>
      <div class="zone-right">
        <span v-if="evaluation.velocityMmS !== null" class="zone-val mono">
          {{ formatNumber(evaluation.velocityMmS, 2) }} <small>mm/s</small>
        </span>
        <StatusBadge :tone="zoneTone(evaluation.zone)" dot>
          {{ evaluation.zone === "?" ? "待完善条件" : `分区 ${evaluation.zone}` }}
        </StatusBadge>
      </div>
    </div>

    <div class="zone-bar-wrap">
      <div class="zone-bar" role="img" :aria-label="`振动烈度分区 ${evaluation.zone}`">
        <div class="seg seg-a" :style="{ width: `${segments.pA}%` }">A</div>
        <div class="seg seg-b" :style="{ width: `${segments.pB}%` }">B</div>
        <div class="seg seg-c" :style="{ width: `${segments.pC}%` }">C</div>
        <div class="seg seg-d" :style="{ width: `${segments.pD}%` }">D</div>
      </div>
      <div
        v-if="markerPercent !== null"
        class="zone-marker"
        :style="{ left: `${markerPercent}%` }"
        :title="`当前测值 ${formatNumber(evaluation.velocityMmS, 2)} mm/s RMS`"
      />
    </div>

    <div class="zone-ticks mono">
      <span>0</span>
      <span>A/B {{ segments.ab }}</span>
      <span>B/C {{ segments.bc }}</span>
      <span>C/D {{ segments.cd }} mm/s</span>
    </div>

    <p v-if="evaluation.zone === '?' && evaluation.reason" class="zone-reason">
      未判定原因：{{ evaluation.reason }}（请在「机器与工况」完善绑定、稳态转速或安装校验）
    </p>
    <p v-else-if="!compact" class="zone-desc">
      {{ zoneDescription(evaluation.zone) }} · 依据：{{ evaluation.basis }}
    </p>
  </div>
</template>

<style scoped>
.zone-card {
  padding: 14px 16px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  display: flex;
  flex-direction: column;
  gap: 8px;
}
.zone-compact {
  padding: 10px 12px;
  gap: 6px;
}
.zone-head {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
}
.zone-title-wrap {
  display: flex;
  flex-direction: column;
  gap: 2px;
}
.zone-std {
  font-size: 13px;
  font-weight: 650;
  color: var(--text);
}
.zone-meta {
  font-size: 12px;
  color: var(--muted);
}
.zone-right {
  display: flex;
  align-items: center;
  gap: 8px;
}
.zone-val {
  font-size: 15px;
  font-weight: 700;
  color: var(--text);
}
.zone-val small {
  font-size: 11px;
  font-weight: 500;
  color: var(--muted);
}
.zone-bar-wrap {
  position: relative;
  padding: 4px 0;
}
.zone-bar {
  display: flex;
  height: 18px;
  border-radius: 6px;
  overflow: hidden;
  font-size: 10px;
  font-weight: 700;
  color: #ffffff;
}
.seg {
  display: flex;
  align-items: center;
  justify-content: center;
  min-width: 14px;
}
.seg-a {
  background: #10b981;
}
.seg-b {
  background: #0284c7;
}
.seg-c {
  background: #f59e0b;
}
.seg-d {
  background: #ef4444;
}
.zone-marker {
  position: absolute;
  top: 0;
  bottom: 0;
  width: 3px;
  transform: translateX(-50%);
  background: var(--text);
  border-radius: 2px;
  box-shadow: 0 0 0 2px var(--bg-surface);
}
.zone-ticks {
  display: flex;
  justify-content: space-between;
  font-size: 11px;
  color: var(--muted);
}
.zone-reason {
  margin: 0;
  font-size: 12px;
  color: var(--warn);
}
.zone-desc {
  margin: 0;
  font-size: 12px;
  color: var(--muted);
}
</style>
