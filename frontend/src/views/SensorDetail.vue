<script setup lang="ts">
import { vSelectionRail } from "../appearance/selectionRail";
import { computed, onBeforeUnmount, ref, shallowRef, watch } from "vue";
import {
  onBeforeRouteLeave,
  onBeforeRouteUpdate,
  useRoute,
  useRouter,
} from "vue-router";
import {
  ArrowLeft,
  Cable,
  RefreshCw,
  Activity,
  Waves,
  SlidersHorizontal,
  Settings2,
} from "lucide-vue-next";
import { downloadJson, isMock, store } from "../store";
import { iioWriteReason } from "../capabilities";
import { sensorRuntime } from "../runtime";
import { formatTime } from "../domain";
import { getFeatureDefinitions, type IioDefinition } from "../telemetry/iio";
import { useTelemetry } from "../telemetry/useTelemetry";
import { validRawBatch, validSoundBatch, type SensorTelemetry } from "../telemetry/types";
import { computeSpectrum } from "../telemetry/fft";
import SignalChart from "../components/SignalChart.vue";
import SignalHistory from "../components/SignalHistory.vue";
import IioControls from "../components/IioControls.vue";
import SoundCapturePanel from "../components/SoundCapturePanel.vue";
import StatusPill from "../components/StatusPill.vue";
import Modal from "../components/Modal.vue";
import Sensors from "./Sensors.vue";
const route = useRoute();
const router = useRouter();
const sensorId = computed(() => String(route.params.id || ""));
const sensor = computed(() =>
  store.data!.sensors.find((s) => s.id === sensorId.value),
);
const telemetryId = computed(() => (sensor.value?.type ? sensorId.value : ""));
const machineName = computed(
  () =>
    store.data!.machines.find((m) => m.id === sensor.value?.machineId)?.name ||
    "尚未分配机器",
);
const { data, error, loading, refreshing, operation, busy, refresh, write, captureSound, resumeSound, pendingSound } =
  useTelemetry(telemetryId);
const frozen = shallowRef<SensorTelemetry | null>(null);
const displayed = computed(() => frozen.value ?? data.value);
function toggleFreeze() {
  frozen.value = frozen.value ? null : data.value;
}
function exportFrame() {
  const frame = displayed.value;
  if (!frame || !sensor.value) return;
  downloadJson(
    `edgesense-${sensor.value.id}-${frame.rawBatch?.id || frame.soundBatch?.id || "features"}.json`,
    {
      schemaVersion: 1,
      simulated: frame.source === "mock",
      sensorId: frame.sensorId,
      configuration: {
        revision: sensor.value.revision,
        mode: sensor.value.mode,
        sampleRate: sensor.value.sampleRate,
      },
      receivedAt: frame.receivedAt,
      exportedAt: new Date().toISOString(),
      frozen: !!frozen.value,
      units: {
        raw: "m/s²",
        sound: "count",
        features: Object.fromEntries(
          definitions.value.map((d) => [d.key, d.unit]),
        ),
      },
      rawBatch: validRawBatch(frame.rawBatch) ? frame.rawBatch : null,
      soundBatch: validSoundBatch(frame.soundBatch) ? frame.soundBatch : null,
      rawBatchQuality: frame.rawBatch?.quality ?? null,
      rawBatchRejected: !!frame.rawBatch && !validRawBatch(frame.rawBatch),
      features: frame.features,
      note: "当前显示数据；批次式采集并非连续历史。缺失值保留为 null，未补造样本。",
    },
  );
}
watch(
  [
    () => sensor.value?.revision,
    () => data.value?.revision,
    () => data.value?.deviceGeneration,
    () => data.value?.mapping.soundDevice,
    () => sensor.value?.sampleRate,
    () => sensor.value?.mode,
  ],
  () => {
    frozen.value = null;
  },
);
watch([() => error.value, () => store.syncing], ([failed, syncing]) => {
  if (failed || !syncing) frozen.value = null;
});
const backTo = computed(() => {
  const value = route.query.returnTo;
  return typeof value === "string" &&
    /^\/(diagnostics|machines|sensors)(\?|$)/.test(value)
    ? value
    : "/sensors";
});
const runtime = computed(() =>
  sensor.value
    ? sensorRuntime(sensor.value, store.data!, store.syncing, store.now)
    : null,
);
const tabs = computed(() => [
  { id: "signals", label: "实时信号", icon: Waves },
  { id: "sound", label: "声音波形", icon: Waves },
  { id: "features", label: "特征趋势", icon: Activity },
  { id: "iio", label: "IIO 配置", icon: SlidersHorizontal },
  { id: "config", label: "接口设置", icon: Settings2 },
  ...(store.data?.serviceCapabilities?.history ? [{ id: "history", label: "历史回放", icon: Activity }] : []),
]);
const tab = computed(() =>
  tabs.value.some((t) => t.id === route.query.tab)
    ? String(route.query.tab)
    : "signals",
);
function setTab(value: string) {
  void router.replace({ query: { ...route.query, tab: value } });
}
const axes = ["x", "y", "z"] as const;
const axisName = (axis: (typeof axes)[number]) => `${axis.toUpperCase()}轴波形`;
const hiddenRawAxes = ref<string[]>([]);
const hiddenSpectrumAxes = ref<string[]>([]);
const featureGroup = ref("all");
const confirmation = ref<{ definition: IioDefinition; value: string } | null>(
  null,
);
const confirmationReason = computed(() =>
  data.value && confirmation.value
    ? iioWriteReason(data.value, confirmation.value.definition.key)
    : "尚未选择待写入属性。",
);
watch(sensorId, () => {
  frozen.value = null;
  hiddenRawAxes.value = [];
  hiddenSpectrumAxes.value = [];
  featureGroup.value = "all";
  confirmation.value = null;
});
const receivedBatch = computed(() => displayed.value?.rawBatch ?? null);
const batch = computed(() =>
  validRawBatch(receivedBatch.value) ? receivedBatch.value : null,
);
const rawSeries = computed(() =>
  axes.map((key) => ({
    name: axisName(key),
    values: batch.value?.axes[key] ?? [],
  })),
);
// Three transforms per immutable batch; visibility changes reuse the results.
const spectra = computed(() =>
  axes.map((axis) => ({
    axis,
    name: axisName(axis),
    result: batch.value
      ? computeSpectrum(batch.value.axes[axis], batch.value.sampleRate)
      : null,
  })),
);
const spectrum = computed(
  () => spectra.value.find((item) => item.result)?.result ?? null,
);
const spectrumSeries = computed(() =>
  spectra.value.map((item) => ({
    name: item.name,
    values: item.result?.amplitudes ?? [],
  })),
);
const visibleSpectra = computed(() =>
  spectra.value.filter((item) => !hiddenSpectrumAxes.value.includes(item.name)),
);
const model = computed(() => data.value?.model);
const definitions = computed(() =>
  model.value ? getFeatureDefinitions(model.value) : [],
);
const groups = computed(() => [
  ...new Set(definitions.value.map((d) => d.group)),
]);
const visibleFeatures = computed(() =>
  definitions.value.filter(
    (d) => featureGroup.value === "all" || d.group === featureGroup.value,
  ),
);
const clock = ref(Date.now());
const lastAdvancedAt = ref(0);
const clockTimer = setInterval(() => {
  clock.value = Date.now();
}, 1000);
onBeforeUnmount(() => clearInterval(clockTimer));
watch(
  () => data.value?.receivedAt,
  (at) => {
    lastAdvancedAt.value = at ? Date.now() : 0;
  },
);
function attr(key: string) {
  const value = data.value?.attributes[key];
  return value?.error ? "—" : (value?.value ?? "—");
}
const acquisition = computed(
  () =>
    ({
      raw: "定长原始采集",
      feature: "特征采集",
      alternating: "原始／特征交替",
    })[attr("feature/sensor_acquisition_mode")] || "等待读回",
);
const linkModes: Record<string, string> = {
  "0": "普通 Modbus",
  "1": "等待原始首包",
  "2": "接收原始数据",
  "3": "排空与恢复",
  "4": "固件升级",
};
const stateFresh = computed(() => {
  const value = data.value?.attributes["feature/sensor_online"];
  const snapshotAt = Date.parse(data.value?.receivedAt || "");
  const valueAt = Date.parse(value?.at || "");
  return (
    !value?.error &&
    Number.isFinite(snapshotAt) &&
    Number.isFinite(valueAt) &&
    clock.value - snapshotAt >= -3000 &&
    clock.value - snapshotAt < (sensor.value?.validForMs ?? 15000) &&
    snapshotAt - valueAt >= -1000 &&
    snapshotAt - valueAt < 15000 &&
    lastAdvancedAt.value > 0 &&
    clock.value - lastAdvancedAt.value < 15000
  );
});
const online = computed(
  () =>
    !error.value &&
    store.syncing &&
    stateFresh.value &&
    attr("feature/sensor_online") === "1",
);
const receivedFeatures = computed(() => displayed.value?.features);
const history = computed(
  () =>
    receivedFeatures.value?.filter((sample) =>
      Number.isFinite(Date.parse(sample.at)),
    ) ?? [],
);
const latest = computed(() => history.value.at(-1));
// The one-second age clock must not create 29 new plot arrays. Reuse plot
// identities until a real feature snapshot or sensor definition changes.
const featurePlots = computed(
  () =>
    new Map(
      definitions.value.map((feature) => [
        feature.key,
        [
          {
            name: feature.label,
            values: history.value.map(
              (sample) => sample.values[feature.key] ?? Number.NaN,
            ),
          },
        ],
      ]),
    ),
);
function featureSeries(key: string) {
  return featurePlots.value.get(key) ?? [];
}
function valueText(key: string) {
  const value = latest.value?.values[key];
  return value == null || !Number.isFinite(value)
    ? "—"
    : Number(value.toFixed(3)).toLocaleString();
}
const timestamps = computed(() =>
  history.value.map((sample) => Date.parse(sample.at)),
);
const latestAge = computed(() =>
  latest.value ? clock.value - Date.parse(latest.value.at) : null,
);
const rawAge = computed(() =>
  batch.value ? clock.value - Date.parse(batch.value.at) : null,
);
function age(ms: number | null) {
  return ms == null || !Number.isFinite(ms)
    ? "尚无样本"
    : ms < -3000
      ? "时间无效"
      : ms < 1000
        ? "刚刚"
        : `${(ms / 1000).toFixed(1)} 秒前`;
}
async function apply() {
  const pending = confirmation.value;
  confirmation.value = null;
  if (pending) await write(pending.definition.key, pending.value);
}
// A command already submitted to the service continues there if a tab changes.
onBeforeRouteLeave(() => {
  confirmation.value = null;
});
onBeforeRouteUpdate(() => {
  confirmation.value = null;
});
</script>
<template>
  <section v-if="!sensor" class="glass empty-state">
    <Cable :size="30" />
    <h2>找不到此传感器</h2>
    <RouterLink class="button secondary" to="/sensors"
      >返回所有传感器</RouterLink
    >
  </section>
  <template v-else>
    <div class="sensor-detail-navigation">
      <RouterLink :to="backTo" class="text-button"
        ><ArrowLeft :size="17" />{{
          backTo === "/sensors" ? "所有传感器" : "返回来源列表"
        }}</RouterLink
      ><label
        >切换接口<select
          :value="sensorId"
          aria-label="切换传感器"
          @change="
            router.push(
              `/sensors/${encodeURIComponent(($event.target as HTMLSelectElement).value)}?tab=${tab}`,
            )
          "
        >
          <option v-for="s in store.data!.sensors" :key="s.id" :value="s.id">
            {{ s.port }} · {{ s.name }}
          </option>
        </select></label
      >
    </div>
    <div class="glass sensor-detail-heading">
      <span class="sensor-detail-icon"><Cable :size="26" /></span>
      <div class="grow" :data-motion-key="sensorId">
        <span class="eyebrow"
          >{{ sensor.port }} /
          {{
            sensor.type
              ? `SSF-MEMS-${sensor.type.toUpperCase()}`
              : "尚未指定型号"
          }}</span
        >
        <h2>{{ sensor.name }}</h2>
        <p>
          {{ machineName
          }}<span v-if="sensor.point"> · {{ sensor.point }}</span>
        </p>
      </div>
      <StatusPill :tone="online ? 'normal' : 'unknown'">{{
        error
          ? "连接中断"
          : online
            ? "链路在线"
            : !sensor.type
              ? "待配置"
              : loading
                ? "正在读取"
                : runtime?.connection.key === "offline"
                  ? "离线"
                  : "链路未验证"
      }}</StatusPill
      ><button
        class="icon-button"
        aria-label="刷新传感器状态"
        :disabled="refreshing"
        @click="refresh"
      >
        <RefreshCw :size="18" :class="{ spin: refreshing }" />
      </button>
    </div>
    <div class="telemetry-source-notice" :class="{ 'text-amber': isMock }">
      {{
        isMock
          ? "本地模拟 · 波形、特征、IIO 读回和写入均为演示，未操作真实传感器。"
          : "设备模式 · 由 C++ 服务读取 IIO 与缓冲区；页面不直接访问 sysfs。"
      }}<span v-if="data">更新于 {{ formatTime(data.receivedAt) }}</span>
    </div>
    <div v-if="error" class="notice error" role="alert">
      <button class="button secondary" :disabled="refreshing" @click="refresh">
        重试读取
      </button>
      {{ error }}。当前显示的是最近收到的数据，不能据此判断传感器仍在正常工作。
    </div>
    <div v-else-if="data && !stateFresh" class="notice warning" role="alert">
      设备状态读回已过期或无有效时间，链路状态未知。以下波形和特征仅作为最近历史显示，IIO
      写入暂不可用。
    </div>
    <details v-if="runtime" class="glass runtime-explanation">
      <summary>状态与原因 · {{ runtime.diagnosis.label }}</summary>
      <dl>
        <div
          v-for="(item, key) in {
            configuration: runtime.configuration,
            connection: runtime.connection,
            acquisition: runtime.acquisition,
            monitoring: runtime.monitoring,
            diagnosis: runtime.diagnosis,
          }"
          :key="key"
        >
          <dt>{{ item.label }}</dt>
          <dd>{{ item.reason }}</dd>
        </div>
      </dl>
    </details>
    <div v-if="data && sensor.type" class="sensor-runtime-grid">
      <div class="glass">
        <span>实际波特率</span
        ><strong
          >{{ attr("feature/sensor_baudrate") }} <small>bps</small></strong
        >
      </div>
      <div class="glass">
        <span>实际采样率</span
        ><strong
          >{{ attr("feature/sensor_sampling_frequency") }}
          <small>Hz</small></strong
        >
      </div>
      <div class="glass">
        <span>采集策略</span
        ><strong class="runtime-text">{{ acquisition }}</strong>
      </div>
      <div class="glass">
        <span>当前总线阶段</span
        ><strong class="runtime-text">{{
          linkModes[attr("raw/raw_link_mode")] || "未知"
        }}</strong>
      </div>
    </div>
    <div
      class="sensor-detail-tabs"
      v-selection-rail="{ value: tab, selector: 'button.selected' }"
      data-liquid-ignore
      role="tablist"
      aria-label="传感器详情分类"
    >
      <button
        v-for="item in tabs"
        :id="`sensor-tab-${item.id}`"
        :key="item.id"
        role="tab"
        :aria-selected="tab === item.id"
        aria-controls="sensor-detail-panel"
        :class="{ selected: tab === item.id }"
        @click="setTab(item.id)"
      >
        <component :is="item.icon" :size="17" />{{ item.label }}
      </button>
    </div>
    <div
      v-if="data && ['signals', 'features', 'sound'].includes(tab)"
      class="page-toolbar signal-analysis-toolbar"
    >
      <button
        class="button secondary"
        :aria-pressed="!!frozen"
        @click="toggleFreeze"
      >
        {{ frozen ? "恢复实时" : "冻结画面" }}</button
      ><span class="small muted">{{
        frozen ? "画面已冻结；采集与诊断继续运行" : "显示服务最近收到的有效数据"
      }}</span
      ><button class="button secondary" @click="exportFrame">
        导出当前显示数据
      </button>
    </div>
    <div v-if="tab === 'iio'" class="notice">
      工程高级配置 ·
      扫描布局、缓冲区等更改会影响当前接口的采集与监测。提交后可查看任务状态与设备读回。
    </div>
    <div
      id="sensor-detail-panel"
      role="tabpanel"
      :aria-labelledby="`sensor-tab-${tab}`"
    >
      <Sensors
        v-if="tab === 'config'"
        :key="sensorId"
        :sensor-id="sensorId"
        embedded
      />
      <SignalHistory v-else-if="tab === 'history'" :key="sensorId" :sensor-id="sensorId" :stale-after-ms="sensor.validForMs" />
      <div v-else-if="loading" class="glass empty-state">
        <RefreshCw :size="26" class="spin" />
        <h3>正在读取此接口</h3>
      </div>
      <div v-else-if="!data || !sensor.type" class="glass empty-state">
        <Cable :size="30" />
        <h3>
          {{ sensor.type ? "此接口暂时没有实时数据" : "请先指定传感器型号" }}
        </h3>
        <p>选择接口设置，配置型号并连接后查看。</p>
        <button class="button secondary" @click="setTab('config')">
          打开接口设置
        </button>
      </div>
      <template v-else-if="tab === 'signals'">
        <section v-if="!isMock && sensor.vibrationEvaluations" class="glass signal-panel">
          <div class="section-heading"><h2>振动严重度</h2></div>
          <p v-if="!sensor.vibrationEvaluations.length" class="muted">此测点尚未配置振动标准。</p>
          <div v-for="result in sensor.vibrationEvaluations" :key="`${result.standard}/${result.channel}`" class="notice">
            <p><strong>{{ result.standard }} · {{ result.channel }}</strong></p>
            <p>{{ result.zone === '?' || !store.syncing ? '未评估' : `${result.zone} 区` }}
              <span v-if="result.zone !== '?' && store.syncing && result.velocityMmS !== null"> · {{ result.velocityMmS.toFixed(3) }} mm/s RMS</span>
              <span v-if="result.reason"> · {{ result.reason }}</span></p>
            <p class="small muted">{{ result.basis }} · {{ result.group }} · {{ result.support === 'rigid' ? '刚性支撑' : '柔性支撑' }} · {{ result.lowHz }}–{{ result.highHz }} Hz</p>
            <p class="small muted">A/B、B/C、C/D 边界 {{ result.boundariesMmS.join(' / ') }} mm/s RMS</p>
          </div>
        </section>
        <section class="glass signal-panel">
          <div class="section-heading" data-motion-reveal>
            <div>
              <span class="eyebrow">TIME DOMAIN</span>
              <h2>三轴振动波形</h2>
              <p class="small muted">
                {{ frozen ? "冻结批次" : "最近完整批次" }} ·
                {{
                  batch
                    ? `${batch.expectedSamples} 组 XYZ / ${batch.sampleRate} Hz`
                    : "等待完整批次"
                }}
              </p>
            </div>
            <span class="tiny-tag">{{ age(rawAge) }}</span>
          </div>
          <SignalChart
            analysis
            axis-controls
            v-model:hidden-series="hiddenRawAxes"
            :series="rawSeries"
            :sample-rate="batch?.sampleRate"
            mode="waveform"
            unit="m/s²"
            :height="248"
            empty-text="尚无通过完整性检查的原始批次；仅特征模式或原始 buffer 未开启时不会产生波形。"
          />
          <div class="signal-frame-meta">
            <span>批次 {{ batch?.id || "—" }}</span
            ><span
              >采样时长
              {{
                batch
                  ? `${(((batch.expectedSamples - 1) / batch.sampleRate) * 1000).toFixed(2)} ms`
                  : "—"
              }}</span
            ><span v-if="batch">{{ formatTime(batch.at) }}</span>
          </div>
          <div class="notice">
            原始采集为每批 1024 组
            XYZ，批间存在通信与等待；横轴由该批采样率计算。IIO
            的主机发布时间戳不等于传感器逐点采样时刻。
          </div>
          <div v-if="data.rawBatch && !batch" class="notice warning">
            最近批次不完整或完整性检查未通过，已停止绘制该批次及 FFT。
          </div>
        </section>
        <section id="sensor-spectrum-panel" class="glass signal-panel">
          <div class="section-heading" data-motion-reveal>
            <div>
              <span class="eyebrow">FREQUENCY DOMAIN</span>
              <h2>振动频谱 · FFT</h2>
              <p class="small muted">去均值 · Hann 窗 · 单边峰值幅度谱</p>
            </div>
          </div>
          <SignalChart
            analysis
            axis-controls
            v-model:hidden-series="hiddenSpectrumAxes"
            :series="spectrumSeries"
            :frequencies="spectrum?.frequencies"
            :sample-rate="batch?.sampleRate"
            mode="spectrum"
            unit="m/s²"
            :height="230"
            empty-text="FFT 需要一份完整、无错误的原始批次。"
          />
          <div class="signal-frame-meta">
            <span
              >频率分辨率 {{ spectrum?.resolution.toFixed(3) || "—" }} Hz</span
            ><span
              >Nyquist
              {{ batch ? (batch.sampleRate / 2).toLocaleString() : "—" }}
              Hz</span
            ><span v-for="item in visibleSpectra" :key="item.axis"
              >{{ item.axis.toUpperCase() }}轴谱峰
              {{ item.result?.peakFrequency?.toFixed(2) ?? "—" }} Hz</span
            >
          </div>
          <p class="small muted">
            每次仅分析一个完整批次，不拼接批次、不补造缺失样本。谱峰仅描述本批信号，不直接表示故障类型。
          </p>
        </section>
        <section class="glass signal-panel">
          <div class="section-heading" data-motion-reveal>
            <h2>设备映射与采集质量</h2>
            <span class="tiny-tag">{{
              data.source === "mock" ? "模拟映射" : "服务已发现"
            }}</span>
          </div>
          <dl class="telemetry-status-list">
            <div>
              <dt>特征设备</dt>
              <dd>
                {{ data.mapping.featureDevice || "未映射真实设备"
                }}<small>{{ data.mapping.featureName }}</small>
              </dd>
            </div>
            <div>
              <dt>原始设备</dt>
              <dd>
                {{ data.mapping.rawDevice || "未映射真实设备"
                }}<small>{{ data.mapping.rawName }}</small>
              </dd>
            </div>
            <div>
              <dt>特征样本年龄</dt>
              <dd>{{ attr("feature/sensor_sample_age_ms") }} ms</dd>
            </div>
            <div>
              <dt>当前轮询周期</dt>
              <dd>{{ attr("feature/sensor_poll_interval_ms") }} ms</dd>
            </div>
            <div>
              <dt>本窗口成功批次</dt>
              <dd>{{ attr("raw/raw_batches") }}</dd>
            </div>
            <div>
              <dt>序号异常 / CRC 错误 / 缓冲丢弃</dt>
              <dd>
                {{ attr("raw/raw_sequence_gaps") }} /
                {{ attr("raw/raw_crc_errors") }} /
                {{ attr("raw/raw_buffer_drops") }}
              </dd>
            </div>
          </dl>
        </section>
      </template>
      <section v-else-if="tab === 'features'" class="feature-workspace">
        <div class="section-heading">
          <div>
            <h2>
              全部特征趋势
              <span class="count-label">{{ definitions.length }}</span>
            </h2>
            <p class="small muted">
              每张图使用已换算的物理值，最多显示最近 120 份快照。最后特征：{{
                age(latestAge)
              }}
            </p>
          </div>
          <label class="feature-filter"
            >特征分组<select v-model="featureGroup" aria-label="特征分组">
              <option value="all">全部特征</option>
              <option v-for="group in groups" :key="group" :value="group">
                {{ group }}
              </option>
            </select></label
          >
        </div>
        <div v-if="data.latestValues && Object.keys(data.latestValues).length" class="glass signal-panel">
          <h3>最新单值读回</h3>
          <p class="small muted">逐项读取的当前值，未组成完整特征帧，不加入趋势历史。</p>
          <dl class="telemetry-status-list">
            <div v-for="(measurement, name) in data.latestValues" :key="name">
              <dt>{{ name }}</dt>
              <dd>{{ measurement.value ?? "—" }} {{ measurement.unit || "" }}<small v-if="measurement.error">{{ measurement.error.message }}</small></dd>
            </div>
          </dl>
        </div>
        <div v-if="!history.length" class="notice">
          尚无特征快照。定长原始采集期间不刷新特征；开启特征或交替采集，并开启特征
          buffer 后等待一轮完整数据。
        </div>
        <div class="feature-trend-grid">
          <article
            v-for="feature in visibleFeatures"
            :key="feature.key"
            v-memo="[feature, featureSeries(feature.key), timestamps]"
            class="glass feature-trend-card"
          >
            <div class="section-heading" data-motion-reveal>
              <div>
                <h3>{{ feature.label }}</h3>
                <code>{{ feature.attribute }}</code>
              </div>
              <strong
                >{{ valueText(feature.key) }}
                <small>{{ feature.unit }}</small></strong
              >
            </div>
            <SignalChart
              analysis
              :series="featureSeries(feature.key)"
              :timestamps="timestamps"
              mode="history"
              :unit="feature.unit"
              :height="164"
              empty-text="等待至少两份有效特征快照"
            />
          </article>
        </div>
      </section>
      <SoundCapturePanel v-else-if="tab === 'sound'" :telemetry="data" :displayed="displayed || data"
        :busy="busy" :connected="online" :pending="!!pendingSound" :frozen="!!frozen" :operation="operation"
        :now="clock" @capture="captureSound" @resume="resumeSound" />
      <IioControls
        v-else-if="tab === 'iio'"
        :key="sensorId"
        :telemetry="data"
        :busy="busy"
        :connected="!error && store.syncing && sensor.enabled && stateFresh"
        @apply="(definition, value) => (confirmation = { definition, value })"
      />
    </div>
    <div
      v-if="operation"
      class="telemetry-operation"
      data-motion-enter
      data-liquid-ignore
      :class="{ failed: operation.state === 'failed' }"
      role="status"
    >
      <RefreshCw v-if="busy" class="spin" :size="17" /><span
        ><strong :data-motion-key="operation.state">{{
          operation.state === "succeeded"
            ? operation.key === "feature/sensor_sound_capture" ? "声音采集已完成" : "已完成并读回"
            : operation.state === "failed"
              ? operation.key === "feature/sensor_sound_capture" ? pendingSound ? "声音结果待确认" : "声音采集失败" : "操作未确认"
              : operation.key === "feature/sensor_sound_capture" ? "正在采集声音" : "正在应用配置"
        }}</strong
        >{{ operation.message
        }}<small v-if="operation.error">{{ operation.error }}</small></span
      >
    </div>
    <Modal
      :model-value="!!confirmation"
      title="应用 IIO 配置"
      description="此操作只作用于当前选中的传感器。以任务完成后的读回值为准。"
      @update:model-value="
        (value) => {
          if (!value) confirmation = null;
        }
      "
      ><dl class="review-list">
        <div>
          <dt>接口</dt>
          <dd>{{ sensor.port }} · {{ sensor.name }}</dd>
        </div>
        <div>
          <dt>属性</dt>
          <dd>{{ confirmation?.definition.key }}</dd>
        </div>
        <div>
          <dt>目标值</dt>
          <dd>{{ confirmation?.value }}</dd>
        </div>
      </dl>
      <div class="notice warning">
        {{
          confirmation?.definition.effect ||
          "驱动可能等待当前采集窗口和在途批次结束；完成前不会把目标值当作已生效值。"
        }}<span v-if="confirmation?.definition.path === 'sensor_baudrate'"
          >改变波特率会保存并重启传感器，真实设备至少等待 8 秒及后续验证。</span
        >
      </div>
      <div v-if="isMock" class="notice">
        当前为模拟写入，仅更新浏览器中的演示状态。
      </div>
      <template #footer
        ><button class="button secondary" @click="confirmation = null">
          返回检查</button
        ><button class="button primary" :disabled="busy || !!confirmationReason" :title="confirmationReason" @click="apply">
          确认写入此传感器
        </button></template
      ></Modal
    >
  </template>
</template>
