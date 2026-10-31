<script setup lang="ts">
import { computed, reactive, ref, watch } from "vue";
import { onBeforeRouteLeave, onBeforeRouteUpdate, useRoute } from "vue-router";
import {
  Cable,
  Check,
  Radio,
  RefreshCw,
  Save,
  Settings2,
  Waves,
  SlidersHorizontal,
  Repeat2,
  Info,
} from "lucide-vue-next";
import { sensorRuntime } from "../runtime";
import { capabilityReason, api, notify, perform, store } from "../store";
import {
  activeLearning,
  formatTime,
  modeLabels,
  sensorConfig,
  validateConfig,
} from "../domain";
import type { AcquisitionMode, Sensor } from "../domain";
import StatusPill from "../components/StatusPill.vue";
import Modal from "../components/Modal.vue";
const configurationReason = computed(() => capabilityReason("configuration"));
const props = defineProps<{ sensorId?: string; embedded?: boolean }>();
const route = useRoute();
const capabilities = computed(() => store.data!.capabilities);
const sensors = computed(() => store.data!.sensors);
const selectedId = ref(
  String(props.sensorId || route.query.id || sensors.value[0]!.id),
);
const selected = computed(
  () =>
    sensors.value.find((s) => s.id === selectedId.value) || sensors.value[0]!,
);
const draft = reactive(sensorConfig(selected.value));
const busy = ref(false);
const saveFailed = ref(false);
const testing = ref(false);
const testMessage = ref("");
const confirmation = ref(false);
const unsavedModal = ref(false);
const pendingId = ref("");
let resolveNavigation: ((allow: boolean) => void) | undefined;
function navigationGuard() {
  if (!dirty.value) return true;
  pendingId.value = "";
  unsavedModal.value = true;
  return new Promise<boolean>((resolve) => {
    resolveNavigation = resolve;
  });
}
onBeforeRouteLeave(navigationGuard);
onBeforeRouteUpdate(navigationGuard);
function finishDiscard(discard: boolean) {
  const resolve = resolveNavigation;
  resolveNavigation = undefined;
  if (discard && !resolve) selectedId.value = pendingId.value;
  unsavedModal.value = false;
  resolve?.(discard);
}
function discardModalChanged(open: boolean) {
  if (!open && resolveNavigation) finishDiscard(false);
}
const capability = computed(() =>
  capabilities.value.find((c) => c.id === draft.type),
);
const dirty = computed(
  () => JSON.stringify(draft) !== JSON.stringify(sensorConfig(selected.value)),
);
const learning = computed(() =>
  store.data!.jobs.some(
    (j) => j.sensorId === selected.value.id && activeLearning(j),
  ),
);
const modes: {
  value: AcquisitionMode;
  title: string;
  desc: string;
  icon: typeof Waves;
}[] = [
  {
    value: "raw",
    title: "原始振动",
    desc: "波形采集与原始振动诊断",
    icon: Waves,
  },
  {
    value: "feature",
    title: "特征数据",
    desc: "特征采集与特征模型诊断",
    icon: SlidersHorizontal,
  },
  {
    value: "alternating",
    title: "两种交替",
    desc: "轮流采集，两个模型分别诊断",
    icon: Repeat2,
  },
];
function select(id: string) {
  if (dirty.value) {
    pendingId.value = id;
    unsavedModal.value = true;
  } else selectedId.value = id;
}
watch(selectedId, () => {
  Object.assign(draft, sensorConfig(selected.value));
  testMessage.value = "";
});
function typeChanged() {
  const cap = capability.value;
  if (cap?.available) {
    if (!cap.baudRates.includes(draft.baudRate))
      draft.baudRate = cap.baudRates.includes(128000)
        ? 128000
        : cap.baudRates[0]!;
    if (!cap.sampleRates.includes(draft.sampleRate)) draft.sampleRate = 5333.4;
    if (draft.name === "待配置接口") draft.name = "新传感器";
  }
}
async function test() {
  if (testing.value || busy.value) return;
  testing.value = true;
  testMessage.value = "";
  try {
    const tested = { ...draft };
    const result = await api.testConnection(tested);
    testMessage.value = result.message;
    if (
      result.success &&
      !dirty.value &&
      JSON.stringify(tested) === JSON.stringify(sensorConfig(selected.value))
    )
      store.connectionChecks[tested.id] = tested.revision ?? "";
    if (!result.success) notify(result.message, "error");
  } catch (e) {
    testMessage.value = e instanceof Error ? e.message : "通信测试失败";
  } finally {
    testing.value = false;
  }
}
function reviewSave() {
  const error = validateConfig(draft, capabilities.value);
  if (error) notify(error, "error");
  else confirmation.value = true;
}
async function save() {
  if (busy.value) return;
  busy.value = true;
  if (
    await perform(
      () => api.saveSensor({ ...draft }),
      "配置结果已同步，请核对读回并测试连接",
    )
  ) {
    Object.assign(draft, sensorConfig(selected.value));
    confirmation.value = false;
    saveFailed.value = false;
    testMessage.value = "";
  } else saveFailed.value = true;
  busy.value = false;
}
async function syncRevision() {
  if (busy.value) return;
  busy.value = true;
  if (await perform(() => api.snapshot())) {
    draft.revision = selected.value.revision;
    notify("已同步修订；保留当前输入，请核对后再保存。");
  }
  busy.value = false;
}
function status(s: Sensor) {
  return !s.type
    ? "未配置"
    : !s.enabled
      ? "已停用"
      : sensorRuntime(s, store.data!, store.syncing, store.now).connection
          .label;
}
</script>
<template>
  <div v-if="!embedded" class="page-toolbar">
    <div class="inline-label">
      <span class="live-dot" />
      {{ sensors.filter((s) => s.online && s.enabled).length }} 个接口在线
      <span class="muted">/ 共 {{ sensors.length }} 个接口</span>
    </div>
    <span class="small muted"
      ><Info :size="14" /> 传感器型号由用户手动指定</span
    >
  </div>
  <div class="sensor-layout" :class="{ 'sensor-config-embedded': embedded }">
    <div v-if="!embedded" class="port-list">
      <button
        v-for="s in sensors"
        :key="s.id"
        class="port-card glass"
        :class="{ selected: selected.id === s.id }"
        @click="select(s.id)"
      >
        <div class="card-top">
          <span class="port-id"><Cable :size="17" />{{ s.port }}</span
          ><StatusPill :tone="s.online && s.enabled ? 'normal' : 'unknown'">{{
            status(s)
          }}</StatusPill>
        </div>
        <h3>{{ s.name }}</h3>
        <p>
          {{
            s.type
              ? capabilities.find((c) => c.id === s.type)?.name
              : "选择接入的传感器型号"
          }}
        </p>
        <div class="port-bottom">
          <span>{{ s.type ? modeLabels[s.mode] : "尚未连接" }}</span
          ><Check v-if="selected.id === s.id" :size="16" />
        </div>
      </button>
    </div>
    <div class="glass config-panel">
      <div v-if="saveFailed" class="notice error" role="alert">
        保存未完成，输入内容已保留。可重试；如遇修订冲突，先同步并核对服务配置。<button
          class="button secondary"
          :disabled="busy"
          @click="syncRevision"
        >
          同步配置修订并核对
        </button>
        <p class="small">
          服务当前：{{ selected.baudRate }} bps · {{ selected.sampleRate }} Hz ·
          {{ modeLabels[selected.mode] }}；页面输入保持不变。
        </p>
      </div>
      <div class="panel-header">
        <div>
          <span class="eyebrow">INTERFACE CONFIGURATION</span>
          <h2>{{ selected.port }} <span class="muted">/</span> 传感器配置</h2>
        </div>
        <span v-if="dirty" class="unsaved">未保存的更改</span
        ><StatusPill v-else :tone="selected.type ? 'normal' : 'unknown'">{{
          selected.type ? "配置已同步" : "等待配置"
        }}</StatusPill>
      </div>
      <form @submit.prevent="reviewSave">
        <p v-if="configurationReason" class="notice" role="status">{{ configurationReason }}</p>
        <fieldset :disabled="busy || learning || !!configurationReason">
          <div class="config-section">
            <div class="section-heading" data-motion-reveal>
              <h3>基本信息</h3>
              <label class="switch-label"
                >启用接口
                <input
                  v-model="draft.enabled"
                  type="checkbox"
                  class="switch"
                  role="switch"
              /></label>
            </div>
            <div class="form-grid">
              <label
                >传感器型号
                <select v-model="draft.type" required @change="typeChanged">
                  <option value="" disabled>请选择传感器型号</option>
                  <option
                    v-for="c in capabilities"
                    :key="c.id"
                    :value="c.id"
                    :disabled="!c.available"
                  >
                    {{ c.name }} · {{ c.description }}
                  </option></select
                ><small>系统不会自动识别型号，请按实物标签选择。</small></label
              ><label
                >传感器名称
                <input
                  v-model="draft.name"
                  maxlength="32"
                  required
                  placeholder="例如：驱动端轴承" /></label
              ><label
                >所属机器
                <select v-model="draft.machineId">
                  <option value="">暂不分配</option>
                  <option
                    v-for="m in store.data!.machines"
                    :key="m.id"
                    :value="m.id"
                  >
                    {{ m.name }}
                  </option>
                </select></label
              ><label
                >安装测点
                <input
                  v-model="draft.point"
                  maxlength="32"
                  placeholder="例如：驱动端轴承座"
              /></label>
            </div>
          </div>
          <details class="config-section advanced-config">
            <summary><Settings2 :size="17" /> 高级通信与采样</summary>
            <p class="small muted">
              影响当前接口及其监测模型。提交后需读回参数、测试连接并等待新批次验证；参数读回不代表稳定性验收。
            </p>
            <div class="form-grid">
              <label
                >波特率
                <select
                  v-model.number="draft.baudRate"
                  :disabled="!capability?.available"
                >
                  <option
                    v-for="rate in capability?.baudRates || [115200]"
                    :key="rate"
                    :value="rate"
                  >
                    {{ rate.toLocaleString() }} bps
                  </option></select
                ><small
                  >波特率变更将保存并重启传感器；真实设备至少等待 8
                  秒及后续验证。</small
                ></label
              ><label
                >采样率
                <select
                  v-model.number="draft.sampleRate"
                  :disabled="!capability?.available"
                >
                  <option
                    v-for="rate in capability?.sampleRates || [5333.4]"
                    :key="rate"
                    :value="rate"
                  >
                    {{ rate.toLocaleString() }} Hz
                  </option></select
                ><small>变更后将检查原始振动模型兼容性。</small></label
              >
            </div>
          </details>
          <div class="config-section">
            <h3 data-motion-reveal>采集模式</h3>
            <div class="mode-grid">
              <label
                v-for="mode in modes"
                :key="mode.value"
                class="mode-option"
                :class="{ selected: draft.mode === mode.value }"
                ><input
                  v-model="draft.mode"
                  type="radio"
                  :value="mode.value"
                  name="acquisition-mode" /><component
                  :is="mode.icon"
                  :size="23" /><strong>{{ mode.title }}</strong
                ><span>{{ mode.desc }}</span
                ><i v-if="draft.mode === mode.value"><Check :size="12" /></i
              ></label>
            </div>
            <div
              v-if="draft.mode === 'alternating'"
              class="inline-info"
              data-motion-enter
            >
              <Repeat2 :size="15" />
              交替采集由后端调度。两条诊断路线分别保留结果与更新时间。
            </div>
          </div>
        </fieldset>
        <div v-if="learning" class="notice">
          此传感器正在学习，配置暂时锁定。请在数据与训练页面完成或取消学习。
        </div>
        <div v-if="testMessage" class="notice" role="status">
          {{ testMessage }}
        </div>
        <div class="config-footer">
          <span class="small muted"
            ><Radio :size="14" />
            {{
              selected.type
                ? `最近数据 ${formatTime(store.data!.updatedAt)}`
                : "保存配置后接入监测"
            }}</span
          >
          <div class="button-row">
            <button
              type="button"
              class="button secondary"
              :disabled="!!configurationReason || testing || busy || learning"
              @click="test"
            >
              <RefreshCw :size="16" :class="{ spin: testing }" />{{
                testing ? "测试中…" : "测试连接"
              }}</button
            ><button
              type="submit"
              class="button primary"
              :disabled="!!configurationReason || busy || !dirty || learning"
            >
              <Save :size="16" />{{ busy ? "正在应用…" : "保存并应用" }}
            </button>
          </div>
        </div>
      </form>
    </div>
  </div>
  <Modal
    v-model="confirmation"
    title="应用传感器配置"
    description="请核对本次配置，应用时可能短暂暂停当前采集。"
    ><dl class="review-list">
      <div>
        <dt>接口与型号</dt>
        <dd>{{ selected.port }} · {{ capability?.name }}</dd>
      </div>
      <div>
        <dt>通信与采样</dt>
        <dd>{{ draft.baudRate }} bps · {{ draft.sampleRate }} Hz</dd>
      </div>
      <div>
        <dt>采集模式</dt>
        <dd>{{ modeLabels[draft.mode] }}</dd>
      </div>
    </dl>
    <div v-if="draft.sampleRate !== selected.sampleRate" class="notice warning">
      采样率已变化。与新采样率不匹配的原始振动模型无法继续诊断，需选择兼容模型或重新学习。
    </div>
    <div v-if="draft.mode !== selected.mode" class="notice">
      未包含在新采集模式中的诊断路线将暂停。
    </div>
    <template #footer
      ><button
        class="button secondary"
        :disabled="busy"
        @click="confirmation = false"
      >
        返回检查</button
      ><button class="button primary" :disabled="!!configurationReason || busy" @click="save">
        {{ busy ? "应用并重新连接…" : "确认应用" }}
      </button></template
    ></Modal
  >
  <Modal
    v-model="unsavedModal"
    title="当前配置尚未保存"
    description="切换接口将放弃本次未保存的修改。"
    @update:model-value="discardModalChanged"
    ><template #footer
      ><button class="button secondary" @click="finishDiscard(false)">
        继续编辑</button
      ><button class="button primary" @click="finishDiscard(true)">
        放弃并切换
      </button></template
    ></Modal
  >
</template>
