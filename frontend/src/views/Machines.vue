<script setup lang="ts">
import { computed, reactive, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  Plus,
  Factory,
  MapPin,
  Pencil,
  ArrowUpRight,
  Cable,
} from "lucide-vue-next";
import { runtimeMachineHealth, sensorRuntime } from "../runtime";
import { capabilityReason, api, isMock, perform, store } from "../store";
import { healthLabels, modeLabels } from "../domain";
import type { Machine } from "../domain";
import StatusPill from "../components/StatusPill.vue";
import Modal from "../components/Modal.vue";
import MachineMonitoring from "../components/MachineMonitoring.vue";
const managementReason = computed(() => capabilityReason("assetManagement"));
const route = useRoute();
const router = useRouter();
function health(m: Machine) {
  return runtimeMachineHealth(m, data.value, store.syncing, store.now);
}
function runtime(s: (typeof data.value.sensors)[number]) {
  return sensorRuntime(s, data.value, store.syncing, store.now);
}
const data = computed(() => store.data!);
const selectedId = ref(
  String(route.query.id || data.value.machines[0]?.id || ""),
);
watch(
  () => route.query.id,
  (id) => {
    if (typeof id === "string") selectedId.value = id;
  },
);
watch(selectedId, (id) => {
  if (id !== route.query.id)
    void router.replace({ query: { ...route.query, id } });
});
const machine = computed(() =>
  data.value.machines.find((m) => m.id === selectedId.value),
);
const members = computed(() =>
  data.value.sensors.filter((s) => s.machineId === selectedId.value),
);
const open = ref(false);
const busy = ref(false);
const draft = reactive<Machine>({
  id: "",
  name: "",
  kind: "离心水泵",
  location: "",
});
function edit(m?: Machine) {
  Object.assign(
    draft,
    { ratedPowerKw: undefined, ratedRpm: undefined },
    m || { id: "", name: "", kind: "离心水泵", location: "" },
  );
  open.value = true;
}
async function save() {
  busy.value = true;
  const machine = { ...draft, ratedPowerKw: typeof draft.ratedPowerKw === "number" ? draft.ratedPowerKw : undefined,
    ratedRpm: typeof draft.ratedRpm === "number" ? draft.ratedRpm : undefined };
  if (await perform(() => api.saveMachine(machine), "机器信息已保存")) {
    if (!selectedId.value) selectedId.value = data.value.machines[0]!.id;
    open.value = false;
  }
  busy.value = false;
}
</script>
<template>
  <p v-if="managementReason" class="notice" role="status">{{ managementReason }}</p>
  <div class="page-toolbar">
    <p class="muted">
      {{ data.machines.length }} 台机器 ·
      {{ data.sensors.filter((s) => s.machineId).length }} 个已分配测点
    </p>
    <button class="button primary" :disabled="!!managementReason" @click="edit()">
      <Plus :size="17" />添加机器
    </button>
  </div>
  <div class="machine-manager">
    <div class="machine-selector">
      <button
        v-for="m in data.machines"
        :key="m.id"
        class="glass machine-select-card"
        data-motion-reveal
        :class="{ selected: selectedId === m.id }"
        @click="selectedId = m.id"
      >
        <div class="card-top">
          <span class="machine-icon"><Factory :size="23" /></span
          ><StatusPill :tone="health(m)">{{
            healthLabels[health(m)]
          }}</StatusPill>
        </div>
        <h3>{{ m.name }}</h3>
        <p>{{ m.kind }}</p>
        <span class="small muted"
          ><MapPin :size="13" />{{ m.location || "未设置位置" }}</span
        >
      </button>
    </div>
    <div v-if="machine" class="glass machine-detail">
      <div class="panel-header">
        <div :data-motion-key="selectedId">
          <span class="eyebrow">MACHINE PROFILE</span>
          <h2>{{ machine.name }}</h2>
          <p class="muted small">{{ machine.kind }} · {{ machine.location }}</p>
        </div>
        <button class="button secondary" :disabled="!!managementReason" @click="edit(machine)">
          <Pencil :size="15" />编辑信息
        </button>
      </div>
      <div class="machine-detail-summary" :data-motion-key="selectedId">
        <div>
          <span>关联测点</span
          ><strong>{{ members.length }}<small> 个</small></strong>
        </div>
        <div>
          <span>在线测点</span
          ><strong
            >{{ members.filter((s) => s.online && s.enabled).length
            }}<small> 个</small></strong
          >
        </div>
        <div>
          <span>整体状态</span
          ><StatusPill :tone="health(machine)">{{
            healthLabels[health(machine)]
          }}</StatusPill>
        </div>
      </div>
      <div class="config-section">
        <div class="section-heading" data-motion-reveal>
          <h3>安装测点</h3>
          <RouterLink to="/sensors" class="text-button"
            >分配传感器 <ArrowUpRight :size="15"
          /></RouterLink>
        </div>
        <p class="small muted">
          未知表示没有全部测点的当前有效报告；暂停、离线和过期均不会汇总为正常。
        </p>
        <div v-if="!members.length" class="empty-state">
          <Cable :size="30" />
          <h3>还没有关联测点</h3>
          <p>在接口与传感器页面选择这台机器，即可关联测点。</p>
        </div>
        <RouterLink
          v-for="s in members"
          :key="s.id"
          :to="`/sensors/${encodeURIComponent(s.id)}?tab=signals&returnTo=${encodeURIComponent(route.fullPath)}`"
          class="point-row"
          data-motion-reveal
          ><span class="stat-icon mint"><Cable :size="19" /></span>
          <div>
            <strong>{{ s.name }}</strong>
            <p>{{ s.point || "未命名测点" }} · {{ s.port }}</p>
          </div>
          <span class="muted small">{{ modeLabels[s.mode] }}</span
          ><StatusPill :tone="runtime(s).diagnosis.tone">{{
            healthLabels[runtime(s).diagnosis.tone]
          }}</StatusPill
          ><ArrowUpRight :size="17"
        /></RouterLink>
      </div>
      <div class="config-section">
        <h3 data-motion-reveal>诊断方式</h3>
        <p class="muted">
          每个测点独立诊断，机器状态由测点结果汇总。可以在 AI
          诊断中创建自定义分组。
        </p>
        <RouterLink
          :to="`/diagnostics?machine=${machine.id}&returnTo=${encodeURIComponent(route.fullPath)}`"
          class="button secondary"
          >配置诊断任务 <ArrowUpRight :size="15"
        /></RouterLink>
      </div>
    </div>
    <div v-else class="glass empty-state">
      <Factory :size="30" />
      <h3>添加你的第一台机器</h3>
      <p>将传感器分配到机器和测点，统一查看运行状态。</p>
    </div>
  </div>
  <MachineMonitoring v-if="!isMock && machine && !managementReason" :machine-id="machine.id" :sensors="data.sensors" />
  <Modal
    v-model="open"
    :title="draft.id ? '编辑机器' : '添加机器'"
    description="用熟悉的名称和位置，快速识别设备。"
    ><form id="machine-form" class="form-stack" @submit.prevent="save">
      <label
        >机器名称<input
          v-model="draft.name"
          placeholder="例如：循环水泵 03"
          required
          maxlength="40" /></label
      ><label
        >机器类型<select v-model="draft.kind">
          <option>离心水泵</option>
          <option>驱动电机</option>
          <option>风机</option>
          <option>减速机</option>
          <option>其他设备</option>
        </select></label
      ><label
        >安装位置<input
          v-model="draft.location"
          placeholder="例如：二号车间 · 冷却系统"
          maxlength="60"
      /></label>
      <template v-if="!isMock">
        <label>额定功率（kW）<input v-model.number="draft.ratedPowerKw" type="number" min="0" step="any" /></label>
        <label>额定转速（r/min）<input v-model.number="draft.ratedRpm" type="number" min="0" step="any" /></label>
      </template>
    </form>
    <template #footer
      ><button class="button secondary" @click="open = false">取消</button
      ><button
        form="machine-form"
        type="submit"
        class="button primary"
        :disabled="!!managementReason || busy"
      >
        {{ busy ? "保存中…" : "保存机器" }}
      </button></template
    ></Modal
  >
</template>
