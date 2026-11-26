<script setup lang="ts">
import { computed, onBeforeUnmount, reactive, ref, shallowRef, watch } from "vue";
import { monitoringState, workKinds, type MonitoringState } from "../api/monitoring";
import { updateMonitoring } from "../api/http";
import { formatTime, type Sensor } from "../domain";
import { perform } from "../store";

const props = defineProps<{ machineId: string; sensors: Sensor[] }>();
const state = shallowRef<MonitoringState>();
const error = ref("");
const saving = ref(false);
const binding = reactive({ sensorId: "", point: "", nonRotating: false, verification: "" });
const work = reactive({ kind: "steady" as keyof typeof workKinds, rpm: 0, loadPercent: undefined as number | undefined, note: "" });
const logs = computed(() => (state.value?.work ?? []).filter(row => row.machineId === props.machineId).slice(-25).reverse());
let controller: AbortController | undefined;
async function refresh() {
  controller?.abort();
  const current = controller = new AbortController();
  error.value = "";
  try { const result = await monitoringState(current.signal); if (!current.signal.aborted) state.value = result; }
  catch (cause) { if (!current.signal.aborted) error.value = cause instanceof Error ? cause.message : String(cause); }
}
watch([() => binding.sensorId, state], ([id]) => {
  const row = state.value?.bindings[id];
  binding.point = row?.point ?? "";
  binding.verification = row?.verification ?? "";
  binding.nonRotating = row?.nonRotating ?? false;
});
watch(() => props.machineId, () => { binding.sensorId = ""; work.note = ""; void refresh(); }, { immediate: true });
onBeforeUnmount(() => controller?.abort());

async function saveBinding(machineId: string) {
  const value = { ...binding, machineId };
  saving.value = true;
  if (await perform(() => updateMonitoring("bindings", value), machineId ? "测点绑定已保存" : "测点绑定已解除")) await refresh();
  saving.value = false;
}
async function saveWork() {
  const value = { ...work, machineId: props.machineId,
    loadPercent: typeof work.loadPercent === "number" ? work.loadPercent : undefined };
  saving.value = true;
  if (await perform(() => updateMonitoring("work", value), "工况已记录")) {
    work.note = "";
    await refresh();
  }
  saving.value = false;
}
</script>

<template>
  <section class="glass settings-panel machine-monitoring">
    <div class="section-heading"><h2>测点与工况</h2><button class="button secondary" @click="refresh">刷新记录</button></div>
    <p v-if="error" role="alert">{{ error }}</p>
    <form class="form-stack" @submit.prevent="saveBinding(machineId)">
      <label>传感器<select v-model="binding.sensorId" required>
        <option value="">选择传感器</option><option v-for="sensor in sensors" :key="sensor.id" :value="sensor.id">{{ sensor.name }} · {{ sensor.port }}{{ sensor.machineId && sensor.machineId !== machineId ? '（已绑定其他机器）' : '' }}</option>
      </select></label>
      <label>测点名称<input v-model="binding.point" required maxlength="40" placeholder="驱动端轴承座" /></label>
      <label class="checkbox"><input v-model="binding.nonRotating" type="checkbox" /> 安装于已确认的非旋转部件</label>
      <label>测量链核验记录<input v-model="binding.verification" maxlength="80" placeholder="标定、安装方向和频带核验报告编号" /></label>
      <div class="section-heading"><button class="button primary" :disabled="saving || !binding.sensorId">保存测点</button>
        <button v-if="state?.bindings[binding.sensorId]?.machineId === machineId" class="button secondary" type="button" :disabled="saving" @click="saveBinding('')">解除绑定</button></div>
    </form>
    <form class="form-stack" @submit.prevent="saveWork">
      <label>工况类型<select v-model="work.kind"><option v-for="(label, kind) in workKinds" :key="kind" :value="kind">{{ label }}</option></select></label>
      <label v-if="work.kind === 'steady'">实测转速（r/min）<input v-model.number="work.rpm" type="number" min="1" max="100000" step="any" required /></label>
      <label>负载（%）<input v-model.number="work.loadPercent" type="number" min="0" max="200" step="any" /></label>
      <label>备注<input v-model="work.note" maxlength="160" /></label>
      <button class="button primary" :disabled="saving">记录工况</button>
    </form>
    <div v-if="logs.length" class="table-wrap">
      <table><thead><tr><th>时间</th><th>工况</th><th>转速</th><th>负载</th><th>操作员</th><th>备注</th></tr></thead>
      <tbody><tr v-for="row in logs" :key="row.id">
        <td>{{ formatTime(row.at, true) }}</td><td>{{ workKinds[row.kind] }}</td><td>{{ row.rpm ? `${row.rpm} r/min` : '—' }}</td>
        <td>{{ row.loadPercent === undefined ? '—' : `${row.loadPercent} %` }}</td><td>{{ row.actor }}</td><td>{{ row.note || '—' }}</td>
      </tr></tbody></table>
    </div>
  </section>
</template>

<style scoped>
.machine-monitoring { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1rem; }
.machine-monitoring > :not(form) { grid-column: 1 / -1; }
.checkbox { display: flex; align-items: center; gap: .5rem; }
@media (max-width: 720px) { .machine-monitoring { grid-template-columns: 1fr; } }
</style>
