<script setup lang="ts">
import { computed, reactive, ref, watch } from "vue";
import {
  SlidersHorizontal,
  Save,
  RotateCcw,
  AlertTriangle,
  CheckCircle2,
  ChevronDown,
  ChevronRight,
  Cpu,
  Clock,
  Layers,
  Terminal,
  KeyRound,
} from "lucide-vue-next";
import StatusBadge from "./StatusBadge.vue";
import ModalDialog from "./ModalDialog.vue";
import {
  buildSettingsMap,
  diffConfiguration,
  draftFromConfiguration,
  validateConfigDraft,
  type ConfigDraft,
} from "../telemetry/configDiff";
import { getIioDefinitions, validateIioWrite, type IioDefinition } from "../telemetry/iio";
import type { DeviceOperation, SensorTelemetry } from "../telemetry/types";
import {
  CLOCK_LABELS,
  FEATURE_ENABLE_BITS,
  MODE_LABELS,
  POLL_MODE_LABELS,
  formatTime,
} from "../utils/format";
import { openOperatorAuth, isWriteProtected } from "../store/appStore";
import { hasOperatorAuth, isMockMode } from "../api/client";

const props = defineProps<{
  telemetry: SensorTelemetry;
  operationBusy: boolean;
  lastOperation: DeviceOperation | null;
}>();

const emit = defineEmits<{
  submitComposite: [settings: Record<string, string>];
  submitSingle: [key: string, value: string];
}>();

const config = computed(() => props.telemetry.configuration);
const draft = ref<ConfigDraft | null>(null);
const dirty = ref(false);
const reviewOpen = ref(false);

function syncFromTelemetry(force = false) {
  if (!config.value) return;
  if (!draft.value || force || !dirty.value) {
    draft.value = draftFromConfiguration(config.value);
    dirty.value = false;
  }
}

watch(
  () => [props.telemetry.sensorId, props.telemetry.configuration] as const,
  ([nextId], prev) => {
    const sensorChanged = !prev || prev[0] !== nextId;
    syncFromTelemetry(sensorChanged);
  },
  { immediate: true, deep: false },
);

const changes = computed(() => {
  if (!draft.value || !config.value) return [];
  return diffConfiguration(draft.value, config.value, props.telemetry.model);
});

const validationError = computed(() => {
  if (!draft.value || !config.value) return null;
  return validateConfigDraft(draft.value, config.value, props.telemetry.model);
});

const canConfigure = computed(
  () =>
    props.telemetry.serviceCapabilities.configuration &&
    props.telemetry.deviceCapabilities.configuration.available &&
    props.telemetry.online,
);

const needsAuthHint = computed(
  () => !isMockMode && isWriteProtected.value && !hasOperatorAuth.value,
);

const hasSerialChange = computed(() => changes.value.some((c) => c.affectsSerial));
const hasPauseChange = computed(() => changes.value.some((c) => c.pausesStream));

function markDirty() {
  dirty.value = true;
}

function toggleFeatureBit(mask: number) {
  if (!draft.value) return;
  draft.value.featureEnableMask = draft.value.featureEnableMask ^ mask;
  markDirty();
}

function resetDraft() {
  syncFromTelemetry(true);
}

function confirmApply() {
  if (validationError.value || changes.value.length === 0) return;
  const settings = buildSettingsMap(changes.value);
  reviewOpen.value = false;
  dirty.value = false;
  emit("submitComposite", settings);
}

const MODE_DESCRIPTIONS: Record<string, string> = {
  alternating: "按设定的窗口时长自动轮询启用的特征/振动/声音路线",
  feature: "专注周期读取 29 项温振声特征寄存器，最低串口负载",
  raw: "持续定长采集三轴原始振动波形，适合高动态波形监控",
  sound: "持续定长采集 16 kHz 声音波形（仅 XYZS 型号支持）",
  off: "暂停全部自动采集，仅保留手动单次抓拍与配置响应",
};

// Advanced Raw IIO Inspector
const showAdvanced = ref(false);
const rawFilter = ref("");
const singleDrafts = reactive<Record<string, string>>({});
const singleErrors = reactive<Record<string, string>>({});

const rawDefs = computed(() => getIioDefinitions(props.telemetry.model, props.telemetry.source));
const rawValuesMap = computed(() =>
  Object.fromEntries(
    Object.entries(props.telemetry.attributes).map(([k, v]) => [k, v.value]),
  ),
);
const filteredRawEntries = computed(() => {
  const q = rawFilter.value.trim().toLowerCase();
  const defMap = new Map(rawDefs.value.map((d) => [d.key, d]));
  const keys = Object.keys(props.telemetry.attributes).sort();
  return keys
    .filter((k) => {
      if (!q) return true;
      const def = defMap.get(k);
      return k.toLowerCase().includes(q) || (def?.label.toLowerCase().includes(q) ?? false);
    })
    .map((k) => ({
      key: k,
      def: defMap.get(k) ?? null,
      val: props.telemetry.attributes[k]!,
      cap: props.telemetry.attributeCapabilities[k],
    }));
});

function submitRawWrite(def: IioDefinition) {
  const val = (singleDrafts[def.key] ?? props.telemetry.attributes[def.key]?.value ?? "").trim();
  const err = validateIioWrite(props.telemetry.model, def, val, rawValuesMap.value);
  if (err) {
    singleErrors[def.key] = err;
    return;
  }
  singleErrors[def.key] = "";
  emit("submitSingle", def.key, val);
}
</script>

<template>
  <div class="config-panel">
    <!-- Top Capability / Error Banners -->
    <div v-if="!telemetry.online" class="banner banner-warn">
      <AlertTriangle :size="16" />
      <span>当前传感器离线，下方展示最近一次缓存的配置快照；恢复在线后方可下发修改。</span>
    </div>
    <div v-else-if="!telemetry.serviceCapabilities.configuration" class="banner banner-info">
      <AlertTriangle :size="16" />
      <span>当前后端运行在禁止配置写入模式（<code>enableConfiguration = false</code>），以下参数为只读状态。</span>
    </div>
    <div v-if="needsAuthHint" class="banner banner-warn" style="justify-content: space-between">
      <span>当前服务启用了操作员写入保护，修改并下发参数前请先载入操作员令牌。</span>
      <button type="button" class="btn btn-secondary btn-sm" @click="openOperatorAuth">
        <KeyRound :size="14" />
        载入操作员令牌
      </button>
    </div>
    <div v-if="telemetry.controlAttributeError" class="banner banner-danger">
      <AlertTriangle :size="16" />
      <span>部分控制属性读回异常：{{ telemetry.controlAttributeError.message }}（采集器将在下一周期自动重试校验）</span>
    </div>

    <!-- Last operation readback / error feedback -->
    <div
      v-if="lastOperation && lastOperation.state === 'failed'"
      class="banner banner-danger"
      role="alert"
    >
      <AlertTriangle :size="16" />
      <div>
        <strong>最近一次配置任务执行失败</strong>（任务 ID <code>{{ lastOperation.id }}</code>）：
        {{ lastOperation.report?.error?.message || lastOperation.message }}
      </div>
    </div>

    <div
      v-if="lastOperation?.report?.readback && Object.keys(lastOperation.report.readback).length"
      class="card readback-card"
    >
      <div class="card-header">
        <div class="row-gap">
          <CheckCircle2 :size="16" style="color: var(--ok)" />
          <div>
            <h3 class="card-title">最近配置下发读回校验</h3>
            <p class="card-subtitle">{{ lastOperation.message }} · 任务 ID <code>{{ lastOperation.id }}</code></p>
          </div>
        </div>
        <StatusBadge :tone="lastOperation.state === 'succeeded' ? 'ok' : 'danger'">
          {{ lastOperation.state === "succeeded" ? "已校验生效" : "执行失败" }}
        </StatusBadge>
      </div>
      <div class="readback-chips">
        <div
          v-for="(entry, k) in lastOperation.report.readback"
          :key="k"
          class="readback-chip mono"
        >
          <span>{{ k }}</span>
          <strong>= {{ entry.value }}</strong>
          <small>{{ formatTime(entry.at) }}</small>
        </div>
      </div>
    </div>

    <!-- Visual Structured Configuration Editor -->
    <template v-if="config && draft">
      <!-- Section 1: Acquisition Mode & Alternating Routes -->
      <div class="card">
        <div class="card-header">
          <div>
            <h3 class="card-title">
              <Layers :size="16" />
              采集调度模式与多路线分配
            </h3>
            <p class="card-subtitle">
              所有改动将在点击底部「审核并下发配置」时通过单次原子复合操作下发并逐项读回校验
            </p>
          </div>
          <StatusBadge v-if="telemetry.acquisition?.configPending" tone="warn" dot pulse>
            驱动应用参数中 (v{{ telemetry.acquisition.appliedConfigVersion }} → v{{ telemetry.acquisition.configVersion }})
          </StatusBadge>
        </div>
        <div class="card-body section-stack">
          <div class="mode-grid" role="radiogroup" aria-label="采集模式">
            <button
              v-for="mode in config.schedule.availableModes"
              :key="mode"
              type="button"
              class="mode-card"
              :class="{ active: draft.mode === mode }"
              :disabled="!canConfigure"
              @click="draft.mode = mode; markDirty()"
            >
              <div class="row-between">
                <strong>{{ MODE_LABELS[mode] || mode }}</strong>
                <code class="mode-code">{{ mode }}</code>
              </div>
              <p>{{ MODE_DESCRIPTIONS[mode] || "" }}</p>
            </button>
          </div>

          <!-- Alternating route matrix -->
          <div class="sub-box">
            <div class="sub-box-title">
              多路线交替开关与窗口时长（允许范围 {{ config.schedule.durationRangeMs.min }}–{{ config.schedule.durationRangeMs.max }} ms）
            </div>
            <div class="route-grid">
              <div class="route-row">
                <label class="toggle-label">
                  <input
                    v-model="draft.altFeature"
                    type="checkbox"
                    :disabled="!canConfigure"
                    @change="markDirty"
                  />
                  <span><strong>特征采集路线</strong> (feature)</span>
                </label>
                <div class="inline-input">
                  <input
                    v-model.number="draft.featureDurationMs"
                    type="number"
                    class="input mono"
                    :min="config.schedule.durationRangeMs.min"
                    :max="config.schedule.durationRangeMs.max"
                    step="500"
                    :disabled="!canConfigure"
                    @input="markDirty"
                  />
                  <span>ms</span>
                </div>
              </div>

              <div class="route-row">
                <label class="toggle-label">
                  <input
                    v-model="draft.altRaw"
                    type="checkbox"
                    :disabled="!canConfigure"
                    @change="markDirty"
                  />
                  <span><strong>原始振动路线</strong> (raw)</span>
                </label>
                <div class="inline-input">
                  <input
                    v-model.number="draft.rawDurationMs"
                    type="number"
                    class="input mono"
                    :min="config.schedule.durationRangeMs.min"
                    :max="config.schedule.durationRangeMs.max"
                    step="500"
                    :disabled="!canConfigure"
                    @input="markDirty"
                  />
                  <span>ms</span>
                </div>
              </div>

              <div v-if="telemetry.model === 'xyzs' && config.schedule.routes.sound.supported" class="route-row">
                <label class="toggle-label">
                  <input
                    v-model="draft.altSound"
                    type="checkbox"
                    :disabled="!canConfigure"
                    @change="markDirty"
                  />
                  <span><strong>声音采集路线</strong> (sound)</span>
                </label>
                <div class="inline-input">
                  <input
                    v-model.number="draft.soundDurationMs"
                    type="number"
                    class="input mono"
                    :min="config.schedule.durationRangeMs.min"
                    :max="config.schedule.durationRangeMs.max"
                    step="500"
                    :disabled="!canConfigure"
                    @input="markDirty"
                  />
                  <span>ms</span>
                </div>
              </div>
            </div>
          </div>

          <div class="form-row-2">
            <div class="field">
              <label>原始振动默认单批点数（<code>sensor_raw_batch_samples</code>）</label>
              <select
                v-model.number="draft.rawBatchSamples"
                class="select mono"
                :disabled="!canConfigure"
                @change="markDirty"
              >
                <option v-for="n in config.schedule.availableRawBatchSamples" :key="n" :value="n">
                  {{ n }} 点（约 {{ Math.round((n / (config.sensor.samplingFrequencyHz || 5333.4)) * 1000) }} ms @ {{ config.sensor.samplingFrequencyHz ?? "—" }} Hz）
                </option>
              </select>
            </div>
          </div>
        </div>
      </div>

      <!-- Section 2: Poll Policy + Sensor Hardware Parameters -->
      <div class="two-col-grid">
        <!-- Poll Policy -->
        <div class="card">
          <div class="card-header">
            <div>
              <h3 class="card-title">
                <SlidersHorizontal :size="16" />
                特征轮询策略
              </h3>
              <p class="card-subtitle">
                当前生效周期：<strong class="mono">{{ config.poll.effectiveIntervalMs ?? "—" }} ms</strong>
              </p>
            </div>
          </div>
          <div class="card-body form-stack">
            <div class="field">
              <label>轮询模式</label>
              <select
                v-model="draft.pollMode"
                class="select"
                :disabled="!canConfigure"
                @change="markDirty"
              >
                <option v-for="pm in config.poll.availableModes" :key="pm" :value="pm">
                  {{ POLL_MODE_LABELS[pm] || pm }} ({{ pm }})
                </option>
              </select>
            </div>
            <div class="field">
              <label>固定轮询周期（ms，{{ config.poll.intervalRangeMs.min }}–{{ config.poll.intervalRangeMs.max }}）</label>
              <input
                v-model.number="draft.pollFixedMs"
                type="number"
                class="input mono"
                :min="config.poll.intervalRangeMs.min"
                :max="config.poll.intervalRangeMs.max"
                step="100"
                :disabled="!canConfigure"
                @input="markDirty"
              />
            </div>
            <div class="form-row-2">
              <div class="field">
                <label>自适应最短周期 (ms)</label>
                <input
                  v-model.number="draft.pollMinMs"
                  type="number"
                  class="input mono"
                  :min="config.poll.intervalRangeMs.min"
                  :max="config.poll.intervalRangeMs.max"
                  step="100"
                  :disabled="!canConfigure"
                  @input="markDirty"
                />
              </div>
              <div class="field">
                <label>自适应最长周期 (ms)</label>
                <input
                  v-model.number="draft.pollMaxMs"
                  type="number"
                  class="input mono"
                  :min="config.poll.intervalRangeMs.min"
                  :max="config.poll.intervalRangeMs.max"
                  step="100"
                  :disabled="!canConfigure"
                  @input="markDirty"
                />
              </div>
            </div>
          </div>
        </div>

        <!-- Hardware Registers -->
        <div class="card">
          <div class="card-header">
            <div>
              <h3 class="card-title">
                <Cpu :size="16" />
                传感器串口与采样寄存器
              </h3>
              <p class="card-subtitle">
                固件版本：<strong class="mono">{{ config.sensor.firmwareVersion ?? "—" }}</strong> ·
                参数开关：<code class="mono">{{ config.sensor.parameterSwitch ?? "—" }}</code>
              </p>
            </div>
          </div>
          <div class="card-body form-stack">
            <div class="field">
              <label>RS485 串口波特率（修改后会触发串口重新协商）</label>
              <select
                v-model.number="draft.baudrate"
                class="select mono"
                :disabled="!canConfigure"
                @change="markDirty"
              >
                <option v-for="b in config.sensor.availableBaudrates" :key="b" :value="b">
                  {{ b.toLocaleString() }} bps
                </option>
              </select>
            </div>
            <div class="form-row-2">
              <div class="field">
                <label>振动采样频率</label>
                <select
                  v-model.number="draft.samplingRateIndex"
                  class="select mono"
                  :disabled="!canConfigure"
                  @change="markDirty"
                >
                  <option
                    v-for="r in config.sensor.availableSamplingRates"
                    :key="r.index"
                    :value="r.index"
                  >
                    {{ r.frequencyHz }} Hz（索引 {{ r.index }}）
                  </option>
                </select>
              </div>
              <div class="field">
                <label>传感器内部采样长度</label>
                <select
                  v-model.number="draft.samplingLengthIndex"
                  class="select mono"
                  :disabled="!canConfigure"
                  @change="markDirty"
                >
                  <option
                    v-for="l in config.sensor.availableSamplingLengths"
                    :key="l.index"
                    :value="l.index"
                  >
                    {{ l.samples }} 点（索引 {{ l.index }}）
                  </option>
                </select>
              </div>
            </div>
          </div>
        </div>
      </div>

      <!-- Section 3: 6-bit Feature Enable Mask (XYZS) + IIO Clocks -->
      <div class="two-col-grid">
        <div v-if="telemetry.model === 'xyzs' && config.sensor.featureEnable.supported" class="card">
          <div class="card-header">
            <div>
              <h3 class="card-title">高低频特征计算使能（6-bit 掩码）</h3>
              <p class="card-subtitle">
                自动换算 <code>sensor_feature_enable</code> 寄存器整数值，无需手工计算二进制位权
              </p>
            </div>
            <StatusBadge tone="info" class="mono">掩码 = {{ draft.featureEnableMask }} (0x{{ draft.featureEnableMask.toString(16).padStart(2, "0") }})</StatusBadge>
          </div>
          <div class="card-body bit-grid">
            <label
              v-for="bit in FEATURE_ENABLE_BITS"
              :key="bit.key"
              class="bit-tile"
              :class="{ checked: (draft.featureEnableMask & bit.mask) !== 0 }"
            >
              <input
                type="checkbox"
                :checked="(draft.featureEnableMask & bit.mask) !== 0"
                :disabled="!canConfigure"
                @change="toggleFeatureBit(bit.mask)"
              />
              <div>
                <strong>{{ bit.label }}</strong>
                <small>{{ bit.desc }}</small>
              </div>
            </label>
          </div>
        </div>

        <div class="card">
          <div class="card-header">
            <div>
              <h3 class="card-title">
                <Clock :size="16" />
                IIO 设备时间戳时钟源
              </h3>
              <p class="card-subtitle">
                修改 <code>raw</code> 或 <code>sound</code> 时钟源时后端会短暂暂停并重启对应波形流
              </p>
            </div>
          </div>
          <div class="card-body form-stack">
            <div class="field">
              <label>特征设备时钟 (<code>feature/current_timestamp_clock</code>)</label>
              <select
                v-model="draft.clockFeature"
                class="select"
                :disabled="!canConfigure"
                @change="markDirty"
              >
                <option v-for="c in config.clocks.availableClocks" :key="c" :value="c">
                  {{ CLOCK_LABELS[c] || c }}
                </option>
              </select>
            </div>
            <div class="field">
              <label>原始振动设备时钟 (<code>raw/current_timestamp_clock</code>)</label>
              <select
                v-model="draft.clockRaw"
                class="select"
                :disabled="!canConfigure"
                @change="markDirty"
              >
                <option v-for="c in config.clocks.availableClocks" :key="c" :value="c">
                  {{ CLOCK_LABELS[c] || c }}
                </option>
              </select>
            </div>
            <div v-if="telemetry.model === 'xyzs' && config.clocks.sound !== null" class="field">
              <label>声音设备时钟 (<code>sound/current_timestamp_clock</code>)</label>
              <select
                v-model="draft.clockSound"
                class="select"
                :disabled="!canConfigure"
                @change="markDirty"
              >
                <option v-for="c in config.clocks.availableClocks" :key="c" :value="c">
                  {{ CLOCK_LABELS[c] || c }}
                </option>
              </select>
            </div>
          </div>
        </div>
      </div>

      <!-- Sticky Apply Bar when dirty -->
      <div v-if="changes.length > 0 || validationError" class="sticky-apply-bar">
        <div class="apply-info">
          <span v-if="validationError" class="apply-error">
            <AlertTriangle :size="16" />
            {{ validationError }}
          </span>
          <template v-else>
            <strong>待应用 {{ changes.length }} 项配置变更</strong>
            <span v-if="hasSerialChange" class="apply-hint">（含串口/硬件寄存器变更）</span>
            <span v-if="hasPauseChange" class="apply-hint">（将短暂重启波形流）</span>
          </template>
        </div>
        <div class="apply-actions">
          <button type="button" class="btn btn-secondary" :disabled="operationBusy" @click="resetDraft">
            <RotateCcw :size="14" />
            放弃修改
          </button>
          <button
            type="button"
            class="btn btn-primary"
            :disabled="Boolean(validationError) || !canConfigure || operationBusy"
            @click="reviewOpen = true"
          >
            <Save :size="15" />
            {{ operationBusy ? "正在下发…" : "审核并下发配置" }}
          </button>
        </div>
      </div>
    </template>

    <!-- Collapsible Advanced Raw IIO Sysfs Inspector -->
    <div class="card">
      <button
        type="button"
        class="accordion-trigger"
        :aria-expanded="showAdvanced"
        @click="showAdvanced = !showAdvanced"
      >
        <div class="row-gap">
          <component :is="showAdvanced ? ChevronDown : ChevronRight" :size="16" />
          <Terminal :size="15" />
          <strong>高级诊断：原始 IIO Sysfs 属性表与单键调试</strong>
          <span class="meta-count">{{ Object.keys(telemetry.attributes).length }} 个节点</span>
        </div>
        <span class="mono path-hint">
          {{ telemetry.mapping.featureDevice || "未发现设备路径" }}
        </span>
      </button>

      <div v-if="showAdvanced" class="advanced-body">
        <div class="mapping-grid mono">
          <div><span>物理父设备</span><strong>{{ telemetry.mapping.parent || "—" }}</strong></div>
          <div><span>Feature 节点</span><strong>{{ telemetry.mapping.featureDevice || "—" }}</strong></div>
          <div><span>Raw 节点</span><strong>{{ telemetry.mapping.rawDevice || "—" }}</strong></div>
          <div><span>Sound 节点</span><strong>{{ telemetry.mapping.soundDevice || "—" }}</strong></div>
        </div>

        <input
          v-model="rawFilter"
          type="search"
          class="input"
          style="max-width: 340px; margin-bottom: 10px"
          placeholder="过滤 sysfs 属性键名…"
        />

        <div class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>属性键</th>
                <th>权限 / 策略</th>
                <th>当前观测值</th>
                <th>读回时刻</th>
                <th>单键调试写入</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="row in filteredRawEntries" :key="row.key">
                <td>
                  <div class="mono" style="font-size: 12px">{{ row.key }}</div>
                  <div v-if="row.def" style="font-size: 11px; color: var(--muted)">{{ row.def.label }}</div>
                </td>
                <td>
                  <StatusBadge :tone="row.cap?.access === 'read' ? 'neutral' : 'info'">
                    {{ row.cap?.access || "read" }} · {{ row.cap?.readPolicy || "slow" }}
                  </StatusBadge>
                </td>
                <td class="mono">
                  <span v-if="row.val.error" style="color: var(--danger)">{{ row.val.error }}</span>
                  <span v-else>{{ row.val.value ?? "—" }}</span>
                </td>
                <td class="mono">{{ formatTime(row.val.at) }}</td>
                <td>
                  <template
                    v-if="
                      row.def &&
                      row.def.access === 'readwrite' &&
                      canConfigure
                    "
                  >
                    <div class="raw-write-cell">
                      <select
                        v-if="row.def.kind === 'enum' && row.def.options"
                        :value="singleDrafts[row.key] ?? row.val.value ?? ''"
                        class="select select-xs mono"
                        @change="singleDrafts[row.key] = ($event.target as HTMLSelectElement).value"
                      >
                        <option v-for="opt in row.def.options" :key="opt.value" :value="opt.value">
                          {{ opt.value }}
                        </option>
                      </select>
                      <input
                        v-else
                        :value="singleDrafts[row.key] ?? row.val.value ?? ''"
                        type="text"
                        class="input input-xs mono"
                        @input="singleDrafts[row.key] = ($event.target as HTMLInputElement).value"
                      />
                      <button
                        type="button"
                        class="btn btn-secondary btn-sm"
                        :disabled="operationBusy"
                        @click="submitRawWrite(row.def)"
                      >
                        写入
                      </button>
                    </div>
                    <div v-if="singleErrors[row.key]" style="font-size: 11px; color: var(--danger); margin-top: 3px">
                      {{ singleErrors[row.key] }}
                    </div>
                  </template>
                  <span v-else style="color: var(--muted); font-size: 12px">—</span>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>

    <!-- Diff Review Modal -->
    <ModalDialog
      :open="reviewOpen"
      title="确认下发复合配置变更"
      subtitle="后端将以单次原子 settings 操作顺序下发以下参数并完成读回校验"
      max-width="620px"
      @close="reviewOpen = false"
    >
      <div class="form-stack">
        <div v-if="hasSerialChange" class="banner banner-warn">
          <AlertTriangle :size="16" />
          <span>本次包含串口波特率或硬件采样寄存器修改，生效期间会有短暂链路重协商与数据间隔。</span>
        </div>
        <div class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>配置项</th>
                <th>当前值</th>
                <th>目标新值</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="item in changes" :key="item.key">
                <td>
                  <strong>{{ item.label }}</strong>
                  <div class="mono" style="font-size: 11px; color: var(--muted)">{{ item.key }}</div>
                </td>
                <td class="mono" style="color: var(--muted)">{{ item.before }}</td>
                <td class="mono" style="color: var(--accent); font-weight: 600">{{ item.after }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="reviewOpen = false">返回修改</button>
        <button type="button" class="btn btn-primary" :disabled="operationBusy" @click="confirmApply">
          <Save :size="15" />
          确认下发（{{ changes.length }} 项）
        </button>
      </template>
    </ModalDialog>
  </div>
</template>

<style scoped>
.config-panel {
  display: flex;
  flex-direction: column;
  gap: 16px;
  padding-bottom: 72px;
}
.section-stack,
.form-stack {
  display: flex;
  flex-direction: column;
  gap: 14px;
}
.row-gap {
  display: flex;
  align-items: center;
  gap: 8px;
}
.readback-card {
  border-color: var(--ok-border);
}
.readback-chips {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
  padding: 0 18px 16px;
}
.readback-chip {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 4px 10px;
  border-radius: var(--radius-sm);
  background: var(--ok-soft);
  border: 1px solid var(--ok-border);
  font-size: 12px;
  color: var(--text);
}
.readback-chip small {
  color: var(--muted);
}
.mode-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(185px, 1fr));
  gap: 10px;
}
.mode-card {
  text-align: left;
  padding: 12px 14px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  color: var(--text);
  cursor: pointer;
  display: flex;
  flex-direction: column;
  gap: 6px;
  transition: border-color 140ms ease, background 140ms ease;
}
.mode-card:hover:not(:disabled) {
  border-color: var(--border-strong);
  background: var(--bg-hover);
}
.mode-card.active {
  border-color: var(--accent);
  background: var(--accent-soft);
  box-shadow: inset 0 0 0 1px var(--accent);
}
.mode-card:disabled {
  opacity: 0.65;
  cursor: not-allowed;
}
.mode-card strong {
  font-size: 13px;
}
.mode-code {
  font-size: 11px;
  color: var(--muted);
}
.mode-card p {
  margin: 0;
  font-size: 12px;
  color: var(--muted);
  line-height: 1.45;
}
.sub-box {
  padding: 14px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
}
.sub-box-title {
  font-size: 12px;
  font-weight: 600;
  color: var(--text-secondary);
  margin-bottom: 10px;
}
.route-grid {
  display: flex;
  flex-direction: column;
  gap: 10px;
}
.route-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 10px;
}
.toggle-label {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  font-size: 13px;
  cursor: pointer;
}
.inline-input {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  font-size: 12px;
  color: var(--muted);
}
.inline-input .input {
  width: 120px;
}
.two-col-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(360px, 1fr));
  gap: 16px;
}
.form-row-2 {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 12px;
}
@media (max-width: 560px) {
  .form-row-2,
  .two-col-grid {
    grid-template-columns: 1fr;
  }
}
.bit-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(200px, 1fr));
  gap: 10px;
}
.bit-tile {
  display: flex;
  align-items: flex-start;
  gap: 10px;
  padding: 10px 12px;
  border-radius: var(--radius-sm);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  cursor: pointer;
}
.bit-tile.checked {
  border-color: var(--accent-border);
  background: var(--accent-soft);
}
.bit-tile strong {
  display: block;
  font-size: 13px;
  color: var(--text);
}
.bit-tile small {
  display: block;
  font-size: 11px;
  color: var(--muted);
  margin-top: 2px;
}
.sticky-apply-bar {
  position: sticky;
  bottom: 14px;
  z-index: 40;
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 12px;
  padding: 12px 18px;
  border-radius: var(--radius-lg);
  border: 1px solid var(--accent-border);
  background: var(--bg-surface);
  box-shadow: var(--shadow-lg);
}
.apply-info {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 6px;
  font-size: 13px;
}
.apply-error {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  color: var(--danger);
  font-weight: 600;
}
.apply-hint {
  color: var(--warn);
  font-size: 12px;
}
.apply-actions {
  display: flex;
  gap: 8px;
}
.accordion-trigger {
  width: 100%;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 14px 18px;
  border: 0;
  background: transparent;
  color: var(--text);
  font: inherit;
  cursor: pointer;
  text-align: left;
}
.accordion-trigger:hover {
  background: var(--bg-hover);
}
.meta-count {
  font-size: 12px;
  color: var(--muted);
}
.path-hint {
  font-size: 12px;
  color: var(--muted);
}
.advanced-body {
  padding: 0 18px 18px;
  border-top: 1px solid var(--border);
  padding-top: 14px;
}
.mapping-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(220px, 1fr));
  gap: 10px;
  margin-bottom: 14px;
  padding: 10px 12px;
  border-radius: var(--radius-sm);
  background: var(--bg-subtle);
  font-size: 12px;
}
.mapping-grid span {
  display: block;
  color: var(--muted);
  font-size: 11px;
}
.mapping-grid strong {
  color: var(--text);
  word-break: break-all;
}
.raw-write-cell {
  display: flex;
  align-items: center;
  gap: 6px;
}
.input-xs,
.select-xs {
  height: 30px;
  padding: 0 8px;
  font-size: 12px;
  max-width: 140px;
}
</style>
