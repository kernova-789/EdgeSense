<script setup lang="ts">
import { computed, reactive, ref } from "vue";
import {
  BrainCircuit,
  Plus,
  ArrowUpRight,
  Pause,
  Play,
  Network,
  Layers,
  LockKeyhole,
  Check,
  Pencil,
} from "lucide-vue-next";
import { api, perform, store } from "../store";
import {
  canMonitor,
  formatTime,
  healthLabels,
  isModelCompatible,
  modeLabels,
  routes,
  routeLabels,
  sensorHealth,
} from "../domain";
import type { DiagnosticTask, Route, Sensor } from "../domain";
import Modal from "../components/Modal.vue";
import StatusPill from "../components/StatusPill.vue";
const data = computed(() => store.data!);
const sensors = computed(() =>
  data.value.sensors.filter((s) => s.type && s.enabled),
);
const open = ref(false);
const busy = ref("");
const draft = reactive<DiagnosticTask>({
  id: "",
  name: "",
  machineId: data.value.machines[0]?.id || "",
  sensorIds: [],
  strategy: "aggregate",
  enabled: true,
});
const choices = computed(() =>
  data.value.sensors.filter((s) => s.machineId === draft.machineId && s.type),
);
function edit(task?: DiagnosticTask) {
  Object.assign(
    draft,
    task
      ? JSON.parse(JSON.stringify(task))
      : {
          id: "",
          name: "",
          machineId: data.value.machines[0]?.id || "",
          sensorIds: [],
          strategy: "aggregate",
          enabled: true,
        },
  );
  open.value = true;
}
async function save() {
  busy.value = "task";
  if (
    await perform(
      () => api.saveTask({ ...draft, sensorIds: [...draft.sensorIds] }),
      "诊断任务已保存",
    )
  )
    open.value = false;
  busy.value = "";
}
async function toggle(s: Sensor) {
  busy.value = s.id;
  await perform(
    () => api.setMonitoring(s.id, !s.monitoring),
    s.monitoring ? "监测已暂停" : "监测已启用",
  );
  busy.value = "";
}
async function model(s: Sensor, r: Route, e: Event) {
  busy.value = s.id;
  await perform(
    () =>
      api.selectModel(
        s.id,
        r,
        (e.target as HTMLSelectElement).value as "generic" | "dedicated",
      ),
    "模型已切换",
  );
  (e.target as HTMLSelectElement).value = data.value.sensors.find(
    (x) => x.id === s.id,
  )!.models[r].source;
  busy.value = "";
}
function hasDedicated(s: Sensor, r: Route) {
  return data.value.jobs.some(
    (j) =>
      j.sensorId === s.id &&
      j.state === "completed" &&
      routes(j.mode).includes(r) &&
      (r !== "raw" || j.sampleRate === s.sampleRate),
  );
}
function taskHealth(task: DiagnosticTask) {
  if (!task.enabled) return "unknown";
  const members = data.value.sensors.filter((s) =>
    task.sensorIds.includes(s.id),
  );
  return members.some(
    (s) => sensorHealth(s, Date.now(), store.syncing) === "warning",
  )
    ? "warning"
    : members.length &&
        members.every(
          (s) => sensorHealth(s, Date.now(), store.syncing) === "normal",
        )
      ? "normal"
      : "unknown";
}
</script>
<template>
  <div class="page-toolbar">
    <p class="muted">
      {{ sensors.filter((s) => s.monitoring).length }} 个测点正在监测 ·
      模型按采集路线独立配置
    </p>
    <RouterLink to="/learning" class="button secondary"
      ><BrainCircuit :size="17" />学习专用模型</RouterLink
    >
  </div>
  <div class="diagnostic-grid">
    <article v-for="s in sensors" :key="s.id" class="glass diagnostic-card">
      <div class="section-heading">
        <div>
          <h3>{{ s.name }}</h3>
          <p class="small muted">{{ s.port }} · {{ modeLabels[s.mode] }}</p>
        </div>
        <StatusPill :tone="sensorHealth(s, Date.now(), store.syncing)">{{
          !s.monitoring
            ? "监测暂停"
            : healthLabels[sensorHealth(s, Date.now(), store.syncing)]
        }}</StatusPill>
      </div>
      <div v-for="r in routes(s.mode)" :key="r" class="model-route">
        <div class="section-heading">
          <strong>{{ routeLabels[r] }}</strong
          ><span v-if="!isModelCompatible(s, r)" class="small text-amber"
            >模型不兼容</span
          ><span v-else class="small muted">v{{ s.models[r].version }}</span>
        </div>
        <select
          :value="s.models[r].source"
          :disabled="busy === s.id"
          :aria-label="`${s.name}${routeLabels[r]}模型`"
          @change="model(s, r, $event)"
        >
          <option value="generic">
            通用模型{{ r === "raw" ? " · 5,333.4 Hz" : "" }}
          </option>
          <option value="dedicated" :disabled="!hasDedicated(s, r)">
            专用模型{{ !hasDedicated(s, r) ? " · 尚未学习" : " · 已就绪" }}
          </option>
        </select>
        <div class="route-status">
          <span>{{
            !s.monitoring
              ? "已暂停"
              : s.phase === r
                ? "正在采集"
                : "等待下一次采集"
          }}</span
          ><span>{{
            isModelCompatible(s, r) && s[`${r}At`]
              ? `${healthLabels[s[`${r}Result`]]} · ${formatTime(s[`${r}At`])}`
              : "暂无有效诊断结果"
          }}</span>
        </div>
      </div>
      <div class="diagnostic-footer">
        <RouterLink :to="`/learning?sensor=${s.id}`" class="text-button"
          >学习正常工况 <ArrowUpRight :size="14" /></RouterLink
        ><button
          class="button small-button"
          :class="s.monitoring ? 'secondary' : 'primary'"
          :disabled="busy === s.id || (!s.monitoring && !canMonitor(s))"
          @click="toggle(s)"
        >
          <Pause v-if="s.monitoring" :size="15" /><Play v-else :size="15" />{{
            s.monitoring ? "暂停" : "启用监测"
          }}
        </button>
      </div>
      <p v-if="!canMonitor(s)" class="small text-amber">
        连接或模型未就绪，请检查配置后启用监测。
      </p>
    </article>
  </div>
  <section class="section-block">
    <div class="section-heading">
      <div>
        <h2>机器诊断任务</h2>
        <p class="muted small">自主选择测点，组合机器的监测方式。</p>
      </div>
      <button class="button secondary" @click="edit()">
        <Plus :size="16" />创建诊断任务
      </button>
    </div>
    <div class="strategy-grid">
      <div class="glass strategy-card">
        <span class="stat-icon mint"><Layers :size="22" /></span>
        <div>
          <h3>独立诊断后汇总</h3>
          <p>各测点独立运行模型，再汇总机器状态。</p>
        </div>
        <StatusPill>可用</StatusPill>
      </div>
      <div class="glass strategy-card unavailable">
        <span class="stat-icon blue"><Network :size="22" /></span>
        <div>
          <h3>多传感器联合模型</h3>
          <p>多个测点共同输入模型，等待后端能力接入。</p>
        </div>
        <LockKeyhole :size="17" />
      </div>
    </div>
    <div v-if="!data.tasks.length" class="glass empty-state">
      <Layers :size="28" />
      <h3>还没有诊断任务</h3>
      <p>创建任务，汇总所选测点的监测结果。</p>
    </div>
    <div v-for="task in data.tasks" :key="task.id" class="glass task-row">
      <span class="stat-icon mint"><Layers :size="20" /></span>
      <div class="grow">
        <h3>{{ task.name }}</h3>
        <p class="muted small">
          {{ data.machines.find((m) => m.id === task.machineId)?.name }} ·
          {{ task.sensorIds.length }} 个测点 · 独立结果汇总
        </p>
      </div>
      <StatusPill :tone="taskHealth(task)">{{
        task.enabled ? healthLabels[taskHealth(task)] : "已暂停"
      }}</StatusPill
      ><button
        class="icon-button"
        :aria-label="`编辑${task.name}`"
        @click="edit(task)"
      >
        <Pencil :size="17" />
      </button>
    </div>
  </section>
  <Modal
    v-model="open"
    :title="draft.id ? '编辑诊断任务' : '创建诊断任务'"
    description="将同一台机器的测点组织为一个诊断分组。"
    ><form id="task-form" class="form-stack" @submit.prevent="save">
      <label
        >任务名称<input
          v-model="draft.name"
          required
          maxlength="40"
          placeholder="例如：水泵轴承综合监测" /></label
      ><label
        >所属机器<select
          v-model="draft.machineId"
          @change="draft.sensorIds = []"
        >
          <option v-for="m in data.machines" :key="m.id" :value="m.id">
            {{ m.name }}
          </option>
        </select></label
      >
      <div>
        <span class="field-label">选择测点</span>
        <div class="checkbox-list">
          <label v-for="s in choices" :key="s.id"
            ><input
              v-model="draft.sensorIds"
              type="checkbox"
              :value="s.id"
            /><span
              >{{ s.name }}<small>{{ s.port }}</small></span
            ></label
          >
          <p v-if="!choices.length" class="muted">这台机器还没有关联传感器。</p>
        </div>
      </div>
      <div>
        <span class="field-label">诊断方式</span>
        <div class="notice"><Check :size="17" /> 独立诊断后汇总</div>
        <div class="notice muted">
          <LockKeyhole :size="16" /> 联合模型暂未支持
        </div>
      </div>
      <label class="switch-label"
        >启用此任务<input
          v-model="draft.enabled"
          type="checkbox"
          class="switch"
          role="switch"
      /></label>
    </form>
    <template #footer
      ><button class="button secondary" @click="open = false">取消</button
      ><button
        type="submit"
        form="task-form"
        class="button primary"
        :disabled="busy === 'task'"
      >
        保存任务
      </button></template
    ></Modal
  >
</template>
