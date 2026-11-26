<script setup lang="ts">
import { onMounted, ref, shallowRef } from "vue";
import { storageStatus } from "../api/history";
import { serviceReadiness } from "../api/monitoring";
import OperatorAccess from "./OperatorAccess.vue";

const props = defineProps<{ history: boolean }>();
const storage = shallowRef<Awaited<ReturnType<typeof storageStatus>>>();
const ready = shallowRef<Awaited<ReturnType<typeof serviceReadiness>>>();
const storageError = ref("");
const readinessError = ref("");
const pending = ref(false);
const mib = (bytes: number) => `${(bytes / 1048576).toFixed(1)} MiB`;
async function refresh() {
  pending.value = true;
  storageError.value = readinessError.value = "";
  const [probe, archive] = await Promise.allSettled([serviceReadiness(), props.history ? storageStatus() : undefined]);
  if (probe.status === "fulfilled") ready.value = probe.value;
  else { ready.value = undefined; readinessError.value = probe.reason instanceof Error && "status" in probe.reason && probe.reason.status === 503 ? "采集未全部就绪，查看各测点以定位离线或过期状态。" : "采集就绪探测失败。"; }
  if (archive.status === "fulfilled") storage.value = archive.value;
  else { storage.value = undefined; storageError.value = archive.reason instanceof Error ? archive.reason.message : String(archive.reason); }
  pending.value = false;
}
onMounted(refresh);
</script>

<template>
  <section class="glass settings-panel">
    <div class="section-heading"><h2>采集与归档状态</h2><button class="button secondary" :disabled="pending" @click="refresh">刷新状态</button></div>
    <p v-if="readinessError" role="status">{{ readinessError }}</p>
    <p v-if="ready">可用测点 {{ ready.readySensors }} / {{ ready.configuredSensors }} · 采集中 {{ ready.acquiringSensors }}</p>
    <p v-if="!history">设备未启用 Replay 归档。</p>
    <p v-if="storageError" role="alert">{{ storageError }}</p>
    <dl v-if="storage" class="review-list">
      <div><dt>磁盘剩余</dt><dd>{{ mib(storage.space.freeBytes) }}</dd></div>
      <div><dt>数据库及 WAL</dt><dd>{{ mib(storage.space.databaseBytes) }} / {{ mib(storage.space.walBytes) }}</dd></div>
      <div><dt>待入库批次</dt><dd>{{ storage.ledger.queuedBatches }}</dd></div>
      <div><dt>已写入 / 已丢弃 / 失败</dt><dd>{{ storage.ledger.committedBatches }} / {{ storage.ledger.droppedBatches }} / {{ storage.ledger.failedBatches }}</dd></div>
      <div v-if="storage.ledger.lastError"><dt>最近入库错误</dt><dd>{{ storage.ledger.lastError.message }}</dd></div>
    </dl>
    <OperatorAccess />
  </section>
</template>
