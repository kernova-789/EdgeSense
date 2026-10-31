<script setup lang="ts">
import { computed, ref, watch } from "vue";
import { useRoute } from "vue-router";
import {
  Sparkles,
  Waves,
  SlidersHorizontal,
  Repeat2,
  Check,
  ArrowRight,
  Play,
  CircleCheck,
  Clock3,
  X,
  Download,
  BrainCircuit,
} from "lucide-vue-next";
import { capabilityReason, api, downloadJson, isMock, perform, store } from "../store";
import {
  activeLearning,
  learningStage,
  learningRouteReady,
  canMonitor,
  formatTime,
  modeLabels,
  routes,
  routeLabels,
  sensorConfig,
} from "../domain";
import type { AcquisitionMode, LearningJob } from "../domain";
import Modal from "../components/Modal.vue";
import StatusPill from "../components/StatusPill.vue";
const route = useRoute();
const learningReason = computed(() => capabilityReason("learning"));
const data = computed(() => store.data!);
const sensors = computed(() =>
  data.value.sensors.filter((s) => s.type && s.enabled),
);
const sensorId = ref(String(route.query.sensor || sensors.value[0]?.id || ""));
const sensor = computed(() =>
  sensors.value.find((s) => s.id === sensorId.value),
);
const mode = ref<AcquisitionMode>(sensor.value?.mode || "alternating");
const open = ref(false);
const confirmed = ref(false);
const busy = ref(false);
const running = computed(() =>
  data.value.jobs.find(
    (j) => j.sensorId === sensorId.value && activeLearning(j),
  ),
);
const completed = computed(
  () => data.value.jobs.filter((j) => j.state === "completed").length,
);
const modes: {
  value: AcquisitionMode;
  title: string;
  description: string;
  icon: typeof Waves;
  tag: string;
}[] = [
  {
    value: "raw",
    title: "原始振动学习",
    description: "学习三轴振动波形中的正常规律，建立原始振动模型。",
    icon: Waves,
    tag: "波形数据",
  },
  {
    value: "feature",
    title: "特征数据学习",
    description: "学习振动、温度与声音等特征的正常变化范围。",
    icon: SlidersHorizontal,
    tag: "特征数据",
  },
  {
    value: "alternating",
    title: "两种都学习",
    description: "交替采集两类数据，分别建立两个独立的专用模型。",
    icon: Repeat2,
    tag: "双模型",
  },
];
watch(sensors, (list) => {
  if (!list.some((s) => s.id === sensorId.value))
    sensorId.value = list[0]?.id || "";
});
watch(sensorId, () => {
  mode.value = sensor.value?.mode || "alternating";
});
function start() {
  confirmed.value = false;
  open.value = true;
}
async function learn() {
  if (busy.value || !sensor.value || !confirmed.value) return;
  busy.value = true;
  if (
    sensor.value.mode !== mode.value &&
    !(await perform(() =>
      api.saveSensor({ ...sensorConfig(sensor.value!), mode: mode.value }),
    ))
  ) {
    busy.value = false;
    return;
  }
  if (
    await perform(
      () => api.startLearning(sensorId.value, mode.value),
      "已开始学习正常工况",
    )
  )
    open.value = false;
  busy.value = false;
}
async function enable(job: LearningJob) {
  busy.value = true;
  for (const r of routes(job.mode).filter((r) => learningRouteReady(job, r)))
    if (!(await perform(() => api.selectModel(job.sensorId, r, "dedicated")))) {
      busy.value = false;
      return;
    }
  const s = data.value.sensors.find((x) => x.id === job.sensorId)!;
  if (canMonitor(s))
    await perform(
      () => api.setMonitoring(s.id, true),
      "专用模型已启用，开始监测",
    );
  busy.value = false;
}
const stage = learningStage;
async function cancelRunning() {
  if (busy.value || !running.value || running.value.state === "cancelling")
    return;
  busy.value = true;
  await perform(
    () => api.cancelLearning(running.value!.id),
    "取消请求已受理，请等待最终状态",
  );
  busy.value = false;
}
function retry(job: LearningJob) {
  sensorId.value = job.sensorId;
  mode.value = job.mode;
  start();
}
function exportJob(job: LearningJob) {
  downloadJson(`edgesense-learning-${job.id}.json`, {
    ...job,
    simulated: isMock,
    note: isMock
      ? "模拟学习记录，不包含真实训练数据或模型文件"
      : "任务记录，不包含模型文件",
  });
}
</script>
<template>
  <div class="learning-intro glass">
    <span class="learning-orb"
      ><Sparkles :size="30" :stroke-width="1.6"
    /></span>
    <div class="grow">
      <span class="eyebrow">LEARN WHAT NORMAL LOOKS LIKE</span>
      <h2>让 AI 认识你的机器</h2>
      <p>保持机器正常运行，学习它的日常表现。无需准备故障样本。</p>
    </div>
    <div class="learning-stat">
      <strong>{{ completed }}</strong
      ><span>已完成学习</span>
    </div>
  </div>
  <div class="learning-workspace glass">
    <div class="section-heading">
      <div>
        <h2>开始一次正常工况学习</h2>
        <p class="muted small">
          选择测点和数据路线，系统将引导你完成后续步骤。
        </p>
      </div>
      <StatusPill tone="blue">{{
        isMock ? "本地模拟" : "边缘训练"
      }}</StatusPill>
    </div>
    <div v-if="!sensors.length" class="notice">
      尚无可学习的测点。<RouterLink to="/sensors"
        >请先配置并启用接口 →</RouterLink
      >
    </div>
    <p v-if="learningReason" class="notice" role="status">{{ learningReason }}</p>
    <div class="learning-target">
      <label
        >选择学习对象<select
          v-model="sensorId"
          :disabled="busy"
          aria-label="选择学习对象"
        >
          <option v-for="s in sensors" :key="s.id" :value="s.id">
            {{ s.name }} · {{ s.port }}
          </option>
        </select></label
      >
      <div v-if="sensor" class="target-info" :data-motion-key="sensorId">
        <span>{{
          data.machines.find((m) => m.id === sensor?.machineId)?.name ||
          "未分配机器"
        }}</span
        ><span class="mono">{{ sensor.sampleRate.toLocaleString() }} Hz</span
        ><span>当前：{{ modeLabels[sensor.mode] }}</span>
      </div>
    </div>
    <div class="learning-modes">
      <label
        v-for="item in modes"
        :key="item.value"
        class="learning-mode"
        :class="{ selected: mode === item.value }"
        ><input
          v-model="mode"
          type="radio"
          name="learning-mode"
          :value="item.value"
          :disabled="!!running || !sensor || !!learningReason" />
        <div class="card-top">
          <component :is="item.icon" :size="25" /><span class="tiny-tag">{{
            item.tag
          }}</span>
        </div>
        <h3>{{ item.title }}</h3>
        <p>{{ item.description }}</p>
        <span class="radio-indicator"
          ><Check v-if="mode === item.value" :size="12" /></span
      ></label>
    </div>
    <div v-if="running" class="active-learning" data-motion-enter>
      <div class="section-heading">
        <div>
          <span class="eyebrow">LEARNING IN PROGRESS</span>
          <h3 :data-motion-key="stage(running)">{{ stage(running) }}</h3>
        </div>
        <strong class="progress-value"
          >{{ running.progress }}<small>%</small></strong
        >
      </div>
      <div
        class="progress-track"
        role="progressbar"
        :aria-valuenow="running.progress"
        aria-valuemin="0"
        aria-valuemax="100"
        aria-label="学习进度"
      >
        <span :style="{ width: `${running.progress}%` }" />
      </div>
      <div class="learning-stages">
        <span
          v-for="item in [
            { id: 'collecting', label: '01 采集' },
            { id: 'quality', label: '02 质量检查' },
            { id: 'training', label: '03 训练' },
            { id: 'evaluating', label: '04 评估' },
          ]"
          :key="item.id"
          :class="{ active: running.stage === item.id }"
          >{{ item.label }}</span
        >
      </div>
      <div class="section-heading">
        <p class="small muted">
          {{
            isMock
              ? "模拟流程约 30 秒，关闭网页后不会继续。"
              : "训练在边缘设备执行，页面同步任务进度。"
          }}
        </p>
        <button
          class="text-button"
          :disabled="!!learningReason || busy || running.state === 'cancelling'"
          @click="cancelRunning"
        >
          <X :size="14" />取消学习
        </button>
      </div>
    </div>
    <div v-else class="learning-action" data-motion-enter>
      <p><CircleCheck :size="17" /> 请覆盖机器常用的转速与负载工况</p>
      <button
        class="button primary"
        :disabled="!!learningReason || !sensor || !sensor.online || busy"
        @click="start"
      >
        <Play :size="16" />开始学习正常工况
      </button>
    </div>
    <div v-if="sensor && sensor.mode !== mode" class="notice">
      开始学习时，当前测点的采集模式将同步调整为“{{ modeLabels[mode] }}”。
    </div>
  </div>
  <section class="section-block">
    <div class="section-heading" data-motion-reveal>
      <h2>
        学习记录 <span class="count-label">{{ data.jobs.length }}</span>
      </h2>
      <RouterLink to="/diagnostics" class="text-button"
        >管理模型 <ArrowRight :size="15"
      /></RouterLink>
    </div>
    <div v-if="!data.jobs.length" class="glass empty-state learning-empty">
      <BrainCircuit :size="32" />
      <h3>专属于机器的模型，从这里开始</h3>
      <p>
        完成第一次正常工况学习后，可在这里查看结果并启用专用模型。<br />学习前也可以使用与当前配置兼容的通用模型。
      </p>
    </div>
    <div v-else class="job-list">
      <article
        v-for="job in data.jobs"
        :key="job.id"
        class="glass job-card"
        :data-job-state="job.state"
      >
        <div class="job-icon" :data-motion-key="job.state" data-motion-reveal>
          <Sparkles v-if="job.state === 'running'" :size="22" /><CircleCheck
            v-else-if="job.state === 'completed'"
            :size="22"
          /><Clock3 v-else :size="22" />
        </div>
        <div class="grow">
          <h3>
            {{ data.sensors.find((s) => s.id === job.sensorId)?.name }}
            <span class="muted small">· {{ modeLabels[job.mode] }}</span>
          </h3>
          <p class="muted small">
            {{ formatTime(job.startedAt, true) }} · {{ stage(job) }}
          </p>
          <div
            v-if="job.routeResults || job.state === 'completed'"
            class="job-routes"
            data-motion-enter
          >
            <span v-for="r in routes(job.mode)" :key="r"
              ><Check v-if="learningRouteReady(job, r)" :size="12" />{{
                routeLabels[r]
              }}：{{
                learningRouteReady(job, r)
                  ? "模型已就绪"
                  : job.routeResults?.[r]?.state === "failed"
                    ? "失败"
                    : "未完成"
              }}</span
            >
          </div>
          <p
            v-if="job.message || job.state === 'failed'"
            class="notice"
            :class="{ error: job.state === 'failed' }"
          >
            {{
              job.message ||
              "服务未提供失败原因，请检查采集状态或寻求技术支持。"
            }}
          </p>
          <p
            v-if="['failed', 'cancelling', 'cancelled'].includes(job.state)"
            class="small muted"
          >
            原有模型继续保留；学习产物需显式启用，失败路线不会覆盖现有模型。
          </p>
          <details>
            <summary>质量与评估</summary>
            <p>采集质量：{{ job.qualitySummary || "未提供" }}</p>
            <p>模型评估：{{ job.evaluationSummary || "未提供" }}</p>
          </details>
        </div>
        <button
          v-if="job.state === 'failed' && job.retryable"
          class="button secondary"
          :disabled="!!learningReason || busy || !!running"
          @click="retry(job)"
        >
          重新学习
        </button>
        <StatusPill
          :tone="
            job.state === 'completed'
              ? 'normal'
              : job.state === 'running'
                ? 'blue'
                : 'unknown'
          "
          >{{
            job.state === "running" ? `${job.progress}%` : stage(job)
          }}</StatusPill
        ><button
          v-if="routes(job.mode).some((r) => learningRouteReady(job, r))"
          class="button secondary"
          :disabled="!!learningReason || !!capabilityReason('monitoring') || busy"
          @click="enable(job)"
        >
          {{
            job.state === "completed"
              ? "启用专用模型"
              : "启用成功路线的专用模型"
          }}</button
        ><button
          class="icon-button"
          aria-label="导出学习记录"
          @click="exportJob(job)"
        >
          <Download :size="17" />
        </button>
      </article>
    </div>
    <p class="small muted">
      {{
        isMock
          ? "刷新会结束本浏览器中的未完成模拟任务，旧模型保留。"
          : "刷新后以服务返回的任务状态为准；页面关闭或请求超时不代表任务已停止。"
      }}
      正常工况学习不等于已验证所有机械故障分类能力。
    </p>
  </section>
  <Modal
    v-model="open"
    title="准备学习正常工况"
    description="这次学习会为所选测点建立正常运行基线。"
    ><dl class="review-list">
      <div>
        <dt>学习对象</dt>
        <dd>{{ sensor?.name }} · {{ sensor?.port }}</dd>
      </div>
      <div>
        <dt>数据路线</dt>
        <dd>{{ modeLabels[mode] }}</dd>
      </div>
      <div>
        <dt>生成模型</dt>
        <dd>
          {{
            mode === "alternating"
              ? "原始振动模型 + 特征模型"
              : mode === "raw"
                ? "原始振动模型"
                : "特征模型"
          }}
        </dd>
      </div>
    </dl>
    <div class="notice">
      请确认机器正常运行，并尽量覆盖常用工况。{{
        isMock
          ? "模拟版本只演示流程，不执行真实 AI 训练。"
          : "开始前请保持设备处于正常工况。"
      }}
    </div>
    <label class="confirmation-check"
      ><input
        v-model="confirmed"
        type="checkbox"
      />我已确认机器处于正常工况</label
    ><template #footer
      ><button class="button secondary" :disabled="busy" @click="open = false">
        取消</button
      ><button
        class="button primary"
        :disabled="!!learningReason || !confirmed || busy"
        @click="learn"
      >
        {{ busy ? "启动中…" : "开始学习" }}
      </button></template
    ></Modal
  >
</template>
