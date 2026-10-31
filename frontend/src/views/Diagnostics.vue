<script setup lang="ts">
import { useRoute, useRouter } from "vue-router";
import { computed, reactive, ref, watch } from "vue";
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
  Activity,
  ArrowRight,
  ChartNoAxesCombined,
  ChevronDown,
  CircleAlert,
  CircleCheck,
  Clock3,
  SlidersHorizontal,
  Thermometer,
  Zap,
} from "lucide-vue-next";
import { sensorRuntime } from "../runtime";
import { capabilityReason, api, isMock, perform, store } from "../store";
import { vSelectionRail } from "../appearance/selectionRail";
import {
  currentDiagnosticReport,
  diagnosticFaultTypes,
} from "../diagnostics/presentation";
import type { DiagnosticFinding, FaultType } from "../diagnostics/types";
import {
  learningRouteReady,
  canMonitor,
  formatTime,
  healthLabels,
  isModelCompatible,
  modeLabels,
  routes,
  routeLabels,
} from "../domain";
import type { DiagnosticTask, Route, Sensor } from "../domain";
import Modal from "../components/Modal.vue";
import StatusPill from "../components/StatusPill.vue";
const route = useRoute();
const router = useRouter();
const sourceReturn = computed(() =>
  typeof route.query.returnTo === "string" &&
  /^\/(settings|machines)(\?|$)/.test(route.query.returnTo)
    ? route.query.returnTo
    : "/",
);
const data = computed(() => store.data!);
const sensors = computed(() =>
  data.value.sensors.filter((s) => s.type && s.enabled),
);
const open = ref(false);
const busy = ref("");
const view = ref(String(route.query.view || "all"));
const faultFilter = ref(String(route.query.fault || ""));
watch([view, faultFilter], () => {
  void router.replace({
    query: {
      ...route.query,
      view: view.value,
      fault: faultFilter.value || undefined,
    },
  });
});
watch(
  () => route.query,
  (query) => {
    view.value = String(query.view || "all");
    faultFilter.value = String(query.fault || "");
  },
);
const reports = computed(
  () =>
    new Map(
      sensors.value.map((sensor) => [
        sensor.id,
        currentDiagnosticReport(sensor, data.value, store.syncing, store.now),
      ]),
    ),
);
const faultTypes = computed(() => diagnosticFaultTypes(data.value));
const reported = computed(() =>
  [...reports.value.values()].filter(
    (report) => report && report.state !== "pending",
  ),
);
const affected = computed(() =>
  sensors.value.filter(
    (sensor) => !!reports.value.get(sensor.id)?.findings.length,
  ),
);
const waiting = computed(() => sensors.value.length - reported.value.length);
const visibleSensors = computed(() =>
  sensors.value.filter((sensor) => {
    const report = reports.value.get(sensor.id);
    return (
      (!route.query.sensor || sensor.id === route.query.sensor) &&
      (!route.query.machine || sensor.machineId === route.query.machine) &&
      (view.value === "all" ||
        (view.value === "waiting"
          ? !report || report.state === "pending"
          : view.value === "valid"
            ? !!report && report.state !== "pending"
            : !!report?.findings.length)) &&
      (!faultFilter.value ||
        report?.findings.some((finding) => finding.code === faultFilter.value))
    );
  }),
);
const inspected = ref<{ sensorId: string; findingId: string } | null>(null);
const detailOpen = computed({
  get: () => !!inspected.value,
  set: (value: boolean) => {
    if (!value) inspected.value = null;
  },
});
const detailSensor = computed(() =>
  sensors.value.find((sensor) => sensor.id === inspected.value?.sensorId),
);
const detailReport = computed(() =>
  inspected.value ? reports.value.get(inspected.value.sensorId) : undefined,
);
const detailFinding = computed(() =>
  detailReport.value?.findings.find(
    (finding) => finding.id === inspected.value?.findingId,
  ),
);
function faultName(finding: DiagnosticFinding) {
  return (
    finding.label ||
    faultTypes.value.find((type) => type.code === finding.code)?.label ||
    finding.code
  );
}
function sourceLabels(finding: DiagnosticFinding) {
  return finding.sources.map((source) => routeLabels[source]).join(" / ");
}
function faultCount(code: string) {
  return affected.value.filter((sensor) =>
    reports.value
      .get(sensor.id)
      ?.findings.some((finding) => finding.code === code),
  ).length;
}
function faultIcon(type: FaultType) {
  return type.group === "temperature"
    ? Thermometer
    : type.code.includes("impact")
      ? Zap
      : type.group === "stability"
        ? ChartNoAxesCombined
        : type.group === "vibration"
          ? Activity
          : CircleAlert;
}
function reportTone(sensor: Sensor) {
  return sensorRuntime(sensor, data.value, store.syncing, store.now).diagnosis
    .tone;
}
function reportLabel(sensor: Sensor) {
  return sensorRuntime(sensor, data.value, store.syncing, store.now).diagnosis
    .label;
}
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
  const control = e.target as HTMLSelectElement;
  const latest = data.value.sensors.find((x) => x.id === s.id);
  if (latest && control.isConnected) control.value = latest.models[r].source;
  busy.value = "";
}
function hasDedicated(s: Sensor, r: Route) {
  return data.value.jobs.some(
    (j) =>
      j.sensorId === s.id &&
      learningRouteReady(j, r) &&
      (r !== "raw" || j.sampleRate === s.sampleRate),
  );
}
function taskHealth(task: DiagnosticTask) {
  if (!task.enabled) return "unknown";
  const members = data.value.sensors.filter((s) =>
    task.sensorIds.includes(s.id),
  );
  const states = members.map((s) => reportTone(s));
  return states.includes("critical")
    ? "critical"
    : states.includes("warning")
      ? "warning"
      : states.length && states.every((s) => s === "normal")
        ? "normal"
        : "unknown";
}
</script>
<template>
  <div
    v-if="
      route.query.sensor ||
      route.query.machine ||
      route.query.from ||
      route.query.returnTo
    "
    class="notice"
  >
    已定位所选对象 <RouterLink to="/diagnostics">查看全部诊断</RouterLink> ·
    <RouterLink :to="sourceReturn">{{
      sourceReturn === "/" ? "返回总览" : "返回来源列表"
    }}</RouterLink>
  </div>
  <section class="glass diagnosis-overview" aria-label="诊断概况">
    <div class="diagnosis-overview-copy">
      <h2>
        诊断概况<span class="tiny-tag">{{
          isMock ? "故障分类演示" : "设备诊断结果"
        }}</span>
      </h2>
      <p class="small muted">查看每个测点的异常类型与依据。</p>
    </div>
    <dl class="diagnosis-stats">
      <div>
        <dt>已启用监测</dt>
        <dd>
          {{ sensors.filter((sensor) => sensor.monitoring).length
          }}<small> 个</small>
        </dd>
      </div>
      <div :class="{ 'has-findings': affected.length }">
        <dt>异常测点</dt>
        <dd>{{ affected.length }}<small> 个</small></dd>
      </div>
      <div>
        <dt>等待分类结果</dt>
        <dd>{{ waiting }}<small> 个</small></dd>
      </div>
    </dl>
    <RouterLink to="/learning" class="button secondary"
      ><BrainCircuit :size="17" />学习正常工况</RouterLink
    >
  </section>
  <section
    class="diagnosis-types-section"
    aria-labelledby="diagnosis-types-title"
  >
    <div class="section-heading">
      <div>
        <h2 id="diagnosis-types-title">异常类型</h2>
        <p class="small muted">按类型查看已报告的异常</p>
      </div>
      <button v-if="faultFilter" class="text-button" @click="faultFilter = ''">
        清除类型筛选
      </button>
      <span v-else class="tiny-tag">{{ faultTypes.length }} 类</span>
    </div>
    <div class="fault-type-grid">
      <button
        v-for="type in faultTypes"
        :key="type.code"
        class="fault-type-card"
        :class="{
          selected: faultFilter === type.code,
          'has-findings': faultCount(type.code) > 0,
        }"
        :aria-label="`筛选${type.label}`"
        :aria-pressed="faultFilter === type.code"
        @click="faultFilter = faultFilter === type.code ? '' : type.code"
      >
        <span class="fault-type-icon"
          ><span v-if="type.axis" class="fault-axis">{{ type.axis }}</span
          ><component v-else :is="faultIcon(type)" :size="19"
        /></span>
        <strong>{{ type.label }}</strong>
        <span class="fault-type-count"
          ><b>{{ reported.length ? faultCount(type.code) : "—" }}</b
          ><small>{{ reported.length ? "个测点" : "等待结果" }}</small></span
        >
        <Check
          v-if="faultFilter === type.code"
          class="option-check"
          :size="14"
        />
      </button>
    </div>
  </section>
  <section
    class="diagnosis-results-section"
    aria-labelledby="diagnosis-results-title"
  >
    <div class="section-heading diagnosis-results-heading">
      <div>
        <h2 id="diagnosis-results-title">测点诊断</h2>
        <p class="small muted">
          {{
            faultFilter
              ? faultTypes.find((type) => type.code === faultFilter)?.label
              : "独立分析每个测点，保留机器整体视角"
          }}
        </p>
      </div>
      <div
        class="segmented"
        role="group"
        aria-label="诊断结果筛选"
        v-selection-rail="{ value: view, selector: 'button.selected' }"
        data-selection-reveal=".diagnosis-results .diagnosis-sensor-heading"
      >
        <button
          :class="{ selected: view === 'all' }"
          :aria-pressed="view === 'all'"
          @click="view = 'all'"
        >
          全部测点
        </button>
        <button
          :class="{ selected: view === 'attention' }"
          :aria-pressed="view === 'attention'"
          @click="view = 'attention'"
        >
          仅看异常</button
        ><button
          :class="{ selected: view === 'waiting' }"
          :aria-pressed="view === 'waiting'"
          @click="view = 'waiting'"
        >
          等待有效结果</button
        ><button
          :class="{ selected: view === 'valid' }"
          :aria-pressed="view === 'valid'"
          @click="view = 'valid'"
        >
          有效结果
        </button>
      </div>
    </div>
    <div class="diagnostic-grid diagnosis-results" data-motion-local>
      <article
        v-for="s in visibleSensors"
        :key="s.id"
        class="glass diagnostic-card diagnosis-result-card"
        :class="{ 'has-findings': reports.get(s.id)?.findings.length }"
      >
        <div
          class="section-heading diagnosis-sensor-heading"
          :data-motion-key="`${view}:${faultFilter}`"
          data-motion-reveal
        >
          <div>
            <h3>{{ s.name }}</h3>
            <p class="small muted">
              {{ s.port }} ·
              {{
                data.machines.find((machine) => machine.id === s.machineId)
                  ?.name || "未分配机器"
              }}
            </p>
          </div>
          <StatusPill :tone="reportTone(s)">{{ reportLabel(s) }}</StatusPill>
        </div>
        <div
          v-if="reports.get(s.id)?.findings.length"
          class="diagnosis-findings"
        >
          <button
            v-for="finding in reports.get(s.id)!.findings"
            :key="finding.id"
            class="diagnosis-finding"
            :class="finding.severity"
            @click="inspected = { sensorId: s.id, findingId: finding.id }"
          >
            <span class="finding-mark"><CircleAlert :size="16" /></span>
            <span class="grow"
              ><strong>{{ faultName(finding) }}</strong
              ><small
                >{{ finding.severity === "critical" ? "重点关注" : "需关注" }} ·
                {{ sourceLabels(finding) }}</small
              ></span
            >
            <ArrowUpRight :size="15" />
          </button>
        </div>
        <div
          v-else
          class="diagnosis-no-findings"
          :class="{ normal: reports.get(s.id)?.state === 'normal' }"
        >
          <CircleCheck
            v-if="reports.get(s.id)?.state === 'normal'"
            :size="25"
          /><Clock3 v-else :size="25" />
          <strong>{{
            reports.get(s.id)?.state === "normal"
              ? "当前未报告异常类型"
              : !store.syncing
                ? "连接恢复后更新诊断"
                : !s.monitoring
                  ? "启用监测后查看结果"
                  : !canMonitor(s)
                    ? "请先检查连接和模型"
                    : "等待新的分类结果"
          }}</strong>
          <p>
            {{
              reports.get(s.id)?.state === "normal"
                ? "持续关注设备的正常工况。"
                : "已有的历史结果不会作为当前正常状态。"
            }}
          </p>
        </div>
        <p class="small muted">
          <StatusPill v-if="!reports.get(s.id)" tone="unknown">{{
            sensorRuntime(s, data, store.syncing, store.now).monitoring.label
          }}</StatusPill>
          {{
            sensorRuntime(s, data, store.syncing, store.now).diagnosis.reason
          }}
        </p>
        <div class="diagnosis-route-chips" aria-label="当前分析模型">
          <span
            v-for="r in routes(s.mode)"
            :key="r"
            :class="{ incompatible: !isModelCompatible(s, r) }"
            >{{ routeLabels[r] }} ·
            {{
              !isModelCompatible(s, r)
                ? "模型不兼容"
                : s.models[r].source === "generic"
                  ? "通用"
                  : "专用"
            }}</span
          >
        </div>
        <details
          class="diagnosis-model-settings"
          data-motion-details=".diagnosis-model-row"
        >
          <summary>
            <SlidersHorizontal :size="15" /><span>模型与采集状态</span
            ><ChevronDown :size="15" />
          </summary>
          <div class="diagnosis-model-content">
            <p class="small muted">
              {{ modeLabels[s.mode] }} ·
              {{
                s.monitoring ? `当前采集${routeLabels[s.phase]}` : "监测已暂停"
              }}
            </p>
            <div
              v-for="r in routes(s.mode)"
              :key="r"
              class="diagnosis-model-row"
            >
              <label :for="`diagnosis-model-${s.id}-${r}`"
                >{{ routeLabels[r]
                }}<small>v{{ s.models[r].version }}</small></label
              >
              <select
                :id="`diagnosis-model-${s.id}-${r}`"
                :value="s.models[r].source"
                :disabled="!!capabilityReason('learning') || busy === s.id"
                :title="capabilityReason('learning')"
                :aria-label="`${s.name}${routeLabels[r]}模型`"
                @change="model(s, r, $event)"
              >
                <option value="generic">
                  通用模型{{ r === "raw" ? " · 5,333.4 Hz" : "" }}
                </option>
                <option value="dedicated" :disabled="!hasDedicated(s, r)">
                  专用模型{{
                    !hasDedicated(s, r) ? " · 尚未学习" : " · 已就绪"
                  }}
                </option>
              </select>
            </div>
          </div>
        </details>
        <div class="diagnostic-footer">
          <RouterLink :to="`/sensors/${s.id}`" class="text-button"
            >信号与趋势 <ArrowRight :size="14"
          /></RouterLink>
          <button
            class="button small-button"
            :class="s.monitoring ? 'secondary' : 'primary'"
            :disabled="!!capabilityReason('monitoring') || busy === s.id || (!s.monitoring && !canMonitor(s))"
            :title="capabilityReason('monitoring')"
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
    <div
      v-if="!visibleSensors.length"
      class="glass empty-state"
      data-motion-local
    >
      <CircleCheck :size="29" />
      <h3>没有符合筛选条件的测点</h3>
      <p>
        {{
          sensors.length
            ? "切换类型或查看全部测点。"
            : "可先配置接口、选择模型并启用监测。"
        }}
      </p>
      <RouterLink v-if="!sensors.length" class="button secondary" to="/sensors"
        >查看接口与传感器</RouterLink
      >
      <button
        v-else
        class="button secondary"
        @click="router.push('/diagnostics')"
      >
        查看全部测点
      </button>
    </div>
    <p v-if="isMock" class="small muted diagnosis-demo-note">
      当前故障类型和诊断依据为界面演示，不代表已运行故障分类模型。
    </p>
  </section>
  <p v-if="capabilityReason('monitoring')" class="notice" role="status">{{ capabilityReason("monitoring") }}</p>
  <section class="section-block">
    <div class="section-heading">
      <div>
        <h2>机器诊断任务</h2>
        <p class="muted small">自主选择测点，组合机器的监测方式。</p>
      </div>
      <button class="button secondary" :disabled="!!capabilityReason('assetManagement')" :title="capabilityReason('assetManagement')" @click="edit()">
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
        :disabled="!!capabilityReason('assetManagement')" :title="capabilityReason('assetManagement')" @click="edit(task)"
      >
        <Pencil :size="17" />
      </button>
    </div>
  </section>
  <Modal
    v-model="detailOpen"
    title="诊断详情"
    scroll-body
    :description="
      detailSensor ? `${detailSensor.name} · ${detailSensor.port}` : '当前测点'
    "
  >
    <div v-if="detailFinding && detailReport" class="diagnosis-detail">
      <div class="diagnosis-detail-title" :class="detailFinding.severity">
        <CircleAlert :size="25" />
        <div>
          <h3>{{ faultName(detailFinding) }}</h3>
          <p>
            {{ detailFinding.severity === "critical" ? "重点关注" : "需关注" }}
          </p>
        </div>
      </div>
      <p class="diagnosis-detail-summary">{{ detailFinding.summary }}</p>
      <section>
        <h3>疑似原因</h3>
        <p>
          {{
            detailFinding.suspectedCauses?.join("；") ||
            "未提供原因，异常现象不等于已确认的机械故障。"
          }}
        </p>
        <h3>尚无法判断</h3>
        <p>
          {{
            detailFinding.limitations?.join("；") ||
            "服务未提供能力边界说明；请结合现场工况确认。"
          }}
        </p>
      </section>
      <p v-if="!detailFinding.evidence?.length" class="notice">
        证据未提供，暂不能进一步判断。
      </p>
      <dl class="diagnosis-evidence">
        <div>
          <dt>模型版本</dt>
          <dd>{{ detailReport.modelVersion || "未提供" }}</dd>
        </div>
        <div v-for="(evidence, i) in detailFinding.evidence || []" :key="i">
          <dt>{{ evidence.label }}</dt>
          <dd>
            {{ evidence.value
            }}<small v-if="evidence.reference"
              >参考：{{ evidence.reference }}</small
            >
          </dd>
        </div>
        <div>
          <dt>分析来源</dt>
          <dd>
            {{ sourceLabels(detailFinding) }}
          </dd>
        </div>
        <div>
          <dt>结果时间</dt>
          <dd>{{ formatTime(detailReport.at, true) }}</dd>
        </div>
      </dl>
      <section v-if="detailFinding.advice?.length" class="diagnosis-advice">
        <h3>建议查看</h3>
        <ul>
          <li v-for="advice in detailFinding.advice" :key="advice">
            {{ advice }}
          </li>
        </ul>
      </section>
      <p v-if="detailReport.simulated" class="notice">
        这是演示诊断，实际分类、判断依据与建议由后续模型和服务提供。
      </p>
    </div>
    <div v-else class="empty-state">
      <Clock3 :size="27" />
      <h3>此结果已不再是当前结果</h3>
      <p>监测暂停、连接中断或配置改变后，请等待新的有效诊断。</p>
    </div>
    <template #footer
      ><button class="button secondary" @click="detailOpen = false">关闭</button
      ><RouterLink
        v-if="detailSensor"
        :to="`/sensors/${encodeURIComponent(detailSensor.id)}?tab=signals&returnTo=${encodeURIComponent(route.fullPath)}`"
        class="button primary"
        @click="detailOpen = false"
        >查看信号 <ArrowUpRight :size="15" /></RouterLink
    ></template>
  </Modal>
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
          aria-label="所属机器"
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
        :disabled="!!capabilityReason('assetManagement') || busy === 'task'"
      >
        保存任务
      </button></template
    ></Modal
  >
</template>
