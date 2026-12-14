<script setup lang="ts">
withDefaults(
  defineProps<{
    tone?: "ok" | "info" | "warn" | "danger" | "neutral";
    dot?: boolean;
    pulse?: boolean;
  }>(),
  { tone: "neutral", dot: false, pulse: false },
);
</script>

<template>
  <span class="badge" :class="`badge-${tone}`">
    <span v-if="dot" class="badge-dot" :class="{ 'badge-dot-pulse': pulse }" />
    <slot />
  </span>
</template>

<style scoped>
.badge {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 2px 9px;
  border-radius: 999px;
  font-size: 12px;
  font-weight: 500;
  line-height: 1.5;
  white-space: nowrap;
  border: 1px solid transparent;
}
.badge-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: currentColor;
  flex-shrink: 0;
}
.badge-dot-pulse {
  animation: es-pulse 1.8s ease-in-out infinite;
}
@keyframes es-pulse {
  0%,
  100% {
    opacity: 1;
    transform: scale(1);
  }
  50% {
    opacity: 0.45;
    transform: scale(0.82);
  }
}
.badge-ok {
  color: var(--ok);
  background: var(--ok-soft);
  border-color: var(--ok-border);
}
.badge-info {
  color: var(--info);
  background: var(--info-soft);
  border-color: var(--info-border);
}
.badge-warn {
  color: var(--warn);
  background: var(--warn-soft);
  border-color: var(--warn-border);
}
.badge-danger {
  color: var(--danger);
  background: var(--danger-soft);
  border-color: var(--danger-border);
}
.badge-neutral {
  color: var(--neutral);
  background: var(--neutral-soft);
  border-color: var(--neutral-border);
}
</style>
