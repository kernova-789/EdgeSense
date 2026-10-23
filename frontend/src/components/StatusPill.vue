<script setup lang="ts">
withDefaults(
  defineProps<{
    tone?: "normal" | "warning" | "critical" | "unknown" | "blue";
    dot?: boolean;
  }>(),
  { tone: "normal", dot: true },
);
</script>
<template>
  <span class="status-pill" :class="tone"><i v-if="dot" /> <slot /></span>
</template>
