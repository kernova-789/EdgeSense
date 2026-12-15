<script setup lang="ts">
import { vSelectionRail } from "../appearance/selectionRail";
import { computed, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  ArrowLeft,
  Waves,
  Activity,
  Mic,
  History,
  SlidersHorizontal,
  RefreshCw,
  Pause,
  Play,
  Download,
  Zap,
  AlertTriangle,
} from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import SignalChart from "../components/SignalChart.vue";
import VibrationZoneCard from "../components/VibrationZoneCard.vue";
import FeatureMonitorPanel from "../components/FeatureMonitorPanel.vue";
import SoundCapturePanel from "../components/SoundCapturePanel.vue";
import HistoryReplayPanel from "../components/HistoryReplayPanel.vue";
import SensorConfigPanel from "../components/SensorConfigPanel.vue";
import { useSensorTelemetry } from "../telemetry/useSensorTelemetry";
import { computeSpectrum } from "../telemetry/fft";
import { rawBatchSamples } from "../telemetry/iio";
import { validRawBatch, type RawBatch } from "../telemetry/types";
import { snapshot } from "../store/appStore";
import {
  CONNECTION_LABELS,
  IDLE_REASON_LABELS,
  MODE_LABELS,
  ROUTE_LABELS,
  downloadJson,
  formatNumber,
  formatTime,
} from "../utils/format";

type TabId = "signals" | "features" | "sound" | "history" | "config";

const route = useRoute();
const router = useRouter();

const sensorId = computed(() => String(route.params.id || ""));
const {
  telemetry,
  loading,
  error,
  operationBusy,
  lastOperation,
  pendingSound,
  soundCaptureState,
  soundCaptureMessage,
  capturedSoundBatch,
  refresh,
  submitSingle,
  submitComposite,
  captureFeature,
  captureRaw,
  captureSound,
  discardPendingSound,
} = useSensorTelemetry(sensorId);

function normalizeTab(raw: unknown): TabId {
  if (raw === "iio") return "config";
  if (
    raw === "signals" ||
    raw === "features" ||
    raw === "sound" ||
    raw === "history" ||
    raw === "config"
  ) {
    return raw;
  }
  return "signals";
}

const activeTab = ref<TabId>(normalizeTab(route.query.tab));
watch([activeTab, () => telemetry.value?.model], ([tab, model]) => {
  if (model === "xyz" && tab === "sound") setTab("signals");
}, { immediate: true });
watch(
  () => route.query.tab,
  (val) => {
    activeTab.value = normalizeTab(val);
  },
);

function setTab(tab: TabId, extraQuery: Record<string, string> = {}) {
  activeTab.value = tab;
  void router.replace({
    name: "sensor-workbench",
    params: { id: sensorId.value },
    query: { tab, ...extraQuery },
  });
}

const allSensors = computed(() => snapshot.value?.sensors ?? []);
const sensorSummary = computed(
  () => allSensors.value.find((s) => s.id === sensorId.value) ?? null,
);

// Freeze raw batch for deep visual inspection without losing background updates
const frozenBatch = ref<RawBatch | null>(null);
const rawCaptureSamples = ref<string>("default");
const hiddenAxes = ref<string[]>([]);

watch(sensorId, () => {
  frozenBatch.value = null;
});

const displayBatch = computed(() => {
  if (frozenBatch.value) return frozenBatch.value;
  const b = telemetry.value?.rawBatch ?? null;
  return validRawBatch(b) ? b : null;
});

function toggleFreeze() {
  if (frozenBatch.value) {
    frozenBatch.value = null;
  } else if (displayBatch.value) {
    frozenBatch.value = displayBatch.value;
  }
}

const waveformSeries = computed(() => {
  const b = displayBatch.value;
  if (!b) return [];
  return [
    { name: "X 轴", color: "var(--signal-1)", values: b.axes.x },
    { name: "Y 轴", color: "var(--signal-2)", values: b.axes.y },
    { name: "Z 轴", color: "var(--signal-3)", values: b.axes.z },
  ];
});

const fftResults = computed(() => {
  const b = displayBatch.value;
  if (!b) return null;
  const x = computeSpectrum(b.axes.x, b.sampleRate);
  const y = computeSpectrum(b.axes.y, b.sampleRate);
  const z = computeSpectrum(b.axes.z, b.sampleRate);
  if (!x || !y || !z) return null;
  return { x, y, z };
});

const spectrumSeries = computed(() => {
  const r = fftResults.value;
  if (!r) return [];
  return [
    { name: "X 轴", color: "var(--signal-1)", values: r.x.amplitudes },
    { name: "Y 轴", color: "var(--signal-2)", values: r.y.amplitudes },
    { name: "Z 轴", color: "var(--signal-3)", values: r.z.amplitudes },
  ];
});

const canManualRaw = computed(
  () =>
    Boolean(
      telemetry.value?.online &&
        telemetry.value.serviceCapabilities.rawCapture &&
        telemetry.value.deviceCapabilities.rawCapture.available,
    ),
);

const canManualFeature = computed(
  () =>
    Boolean(
      telemetry.value?.online &&
        telemetry.value.serviceCapabilities.featureCapture &&
        telemetry.value.deviceCapabilities.featureCapture.available,
    ),
);

const availableRawChoices = computed(() => {
  const current = telemetry.value;
  const list = current?.configuration?.schedule.availableRawBatchSamples ??
    (current ? rawBatchSamples(current.model) : []);
  return [
    { value: "default", label: `默认点数 (${telemetry.value?.configuration?.schedule.rawBatchSamples ?? 1024})` },
    ...list.map((n) => ({ value: String(n), label: `${n} 点` })),
  ];
});

function exportRawJson() {
  if (!displayBatch.value) return;
  downloadJson(`${sensorId.value}-${displayBatch.value.id}.json`, displayBatch.value);
}

const initialHistoryDataType = computed(() =>
  typeof route.query.dataType === "string" ? route.query.dataType : undefined,
);
const initialHistoryStartUs = computed(() => {
  const v = Number(route.query.startUs);
  return Number.isFinite(v) && v > 0 ? v : undefined;
});
const initialHistoryEndUs = computed(() => {
  const v = Number(route.query.endUs);
  return Number.isFinite(v) && v > 0 ? v : undefined;
});

const crcStats = computed(() => {
  const attrs = telemetry.value?.attributes;
  if (!attrs) return null;
  const valid = attrs["feature/sensor_modbus_crc_valid_candidates"]?.value;
  const rejected = attrs["feature/sensor_modbus_crc_rejected_candidates"]?.value;
  if (valid === undefined && rejected === undefined) return null;
  return {
    valid: valid ?? "—",
    rejected: rejected ?? "—",
    hasRejected: rejected !== null && rejected !== undefined && Number(rejected) > 0,
  };
});

const tabs = computed(() => [
  { id: "signals" as const, label: "实时波形与频谱", icon: Waves },
  {
    id: "features" as const,
    label: telemetry.value?.model === "xyz" ? "19 项特征" : "29 项特征",
    icon: Activity,
  },
  ...(telemetry.value?.model !== "xyz"
    ? [{ id: "sound" as const, label: "声音采集", icon: Mic }]
    : []),
  { id: "history" as const, label: "历史回放", icon: History },
  { id: "config" as const, label: "设备配置", icon: SlidersHorizontal },
]);
</script>

<template>
  <div class="workbench">
    <!-- Compact Live Sensor Header -->
    <header class="card card-compact wb-header">
      <div class="row-between">
        <div class="row" style="gap: 10px">
          <button type="button" class="btn btn-ghost btn-sm" @click="router.push('/sensors')">
            <ArrowLeft :size="15" />
            返回列表
          </button>

          <!-- Sensor Quick Switcher -->
          <select
            :value="sensorId"
            class="select sensor-switcher"
            aria-label="切换传感器"
            @change="
              router.push({
                name: 'sensor-workbench',
                params: { id: ($event.target as HTMLSelectElement).value },
                query: { tab: activeTab },
              })
            "
          >
            <option v-for="s in allSensors" :key="s.id" :value="s.id">
              {{ s.name }} ({{ s.port }} · {{ s.online ? "在线" : "离线" }})
            </option>
            <option v-if="!allSensors.some((s) => s.id === sensorId)" :value="sensorId">
              {{ telemetry?.name || sensorId }}
            </option>
          </select>

          <StatusBadge
            v-if="telemetry"
            :tone="telemetry.online ? 'ok' : 'neutral'"
            dot
            :pulse="telemetry.online"
          >
            {{ telemetry.online ? "在线" : "离线" }}
          </StatusBadge>
          <StatusBadge v-if="telemetry?.acquisition" tone="info">
            {{ MODE_LABELS[telemetry.acquisition.appliedMode] || telemetry.acquisition.appliedMode }} ·
            {{ ROUTE_LABELS[telemetry.acquisition.route] || telemetry.acquisition.route }}
          </StatusBadge>
        </div>

        <div class="row" style="gap: 8px">
          <span v-if="telemetry" class="mono small muted">
            {{ telemetry.port }} · {{ telemetry.model.toUpperCase() }} ·
            {{ telemetry.baudRate ? `${telemetry.baudRate.toLocaleString()} bps` : "—" }} ·
            {{ telemetry.sampleRate ? `${telemetry.sampleRate} Hz` : "—" }}
          </span>
          <button type="button" class="btn btn-secondary btn-sm" @click="refresh">
            <RefreshCw :size="14" />
            刷新
          </button>
        </div>
      </div>

      <div v-if="telemetry && (telemetry.rawInfo.cleanupRequired || telemetry.soundInfo.cleanupRequired)" class="text-warn">缓冲区待清理恢复</div>
      <details v-if="telemetry" class="link-diagnostics" :open="!telemetry.online">
        <summary>通信诊断<span v-if="crcStats?.hasRejected" class="text-warn"> · CRC 拒收 {{ crcStats.rejected }}</span></summary>
        <div class="state-strip">
          <span>{{ telemetry.port }} · {{ telemetry.model.toUpperCase() }} · {{ telemetry.baudRate ?? '—' }} bps · {{ telemetry.sampleRate ?? '—' }} Hz</span>
          <span v-if="telemetry.error" class="text-warn">{{ telemetry.error.message }} ({{ telemetry.error.code }})</span>
          <span v-if="displayBatch">振动批次 {{ displayBatch.id }}</span>
          <template v-if="telemetry.acquisition">
            <span>链路状态：<strong>{{ CONNECTION_LABELS[telemetry.acquisition.connection] || telemetry.acquisition.connection }}</strong></span>
            <span>空闲原因：<strong>{{ IDLE_REASON_LABELS[telemetry.acquisition.idleReason] || telemetry.acquisition.idleReason }}</strong></span>
            <span>固件：<strong class="mono">{{ telemetry.configuration?.sensor.firmwareVersion ?? "—" }}</strong></span>
            <span>配置版本：<strong class="mono">v{{ telemetry.acquisition.appliedConfigVersion }}/{{ telemetry.acquisition.configVersion }}</strong></span>
          </template>
          <span v-if="crcStats">
            RS485 CRC：<strong class="mono" :class="crcStats.hasRejected ? 'text-warn' : 'text-ok'">
              通过 {{ crcStats.valid }} / 拒收 {{ crcStats.rejected }}
            </strong>
          </span>
          <span>
            刷新时刻：<strong class="mono">{{ formatTime(telemetry.receivedAt) }}</strong>
          </span>
        </div>
      </details>
    </header>

    <!-- Error / Loading -->
    <div v-if="error" class="banner banner-danger">
      <AlertTriangle :size="16" />
      <span>{{ error }}</span>
    </div>
    <div v-if="!error && loading && !telemetry" class="card empty-state">
      正在加载传感器 {{ sensorId }} 的实时遥测与结构化配置…
    </div>

    <template v-else-if="telemetry">
      <!-- Workbench Tabs -->
      <nav v-selection-rail="{ value: activeTab, selector: '.tab-btn.active' }" class="tabs" role="tablist" aria-label="传感器功能分区">
        <button
          v-for="tab in tabs"
          :key="tab.id"
          type="button"
          role="tab"
          class="tab-btn"
          :class="{ active: activeTab === tab.id }"
          :aria-selected="activeTab === tab.id"
          @click="setTab(tab.id)"
        >
          <component :is="tab.icon" :size="15" />
          {{ tab.label }}
        </button>
      </nav>

      <!-- TAB 1: Real-time Signals & FFT -->
      <section v-if="activeTab === 'signals'" class="stack">
        <!-- Manual Capture & Oscilloscope Controls -->
        <div class="card card-compact capture-tools">
          <div class="row-between">
            <div class="row" style="gap: 8px">
              <StatusBadge
                :tone="telemetry.rawInfo.streaming ? 'ok' : 'neutral'"
                dot
                :pulse="telemetry.rawInfo.streaming"
              >
                {{ telemetry.rawInfo.streaming ? "自动振动波形流" : "按需振动抓拍" }}
              </StatusBadge>
              <StatusBadge v-if="frozenBatch" tone="warn">画面已冻结</StatusBadge>
              <span v-if="displayBatch" class="small muted mono">
                <span class="batch-id">批次 {{ displayBatch.id }} · </span>{{ displayBatch.expectedSamples }} 点 @
                {{ formatNumber(displayBatch.sampleRate, 1) }} Hz ·
                {{ formatTime(displayBatch.at) }}
              </span>
            </div>

            <div class="row" style="gap: 8px">
              <select
                v-model="rawCaptureSamples"
                class="select mono"
                style="width: auto; min-height: 32px; font-size: 12px"
                aria-label="手动振动采集点数"
              >
                <option v-for="c in availableRawChoices" :key="c.value" :value="c.value">
                  {{ c.label }}
                </option>
              </select>
              <button
                type="button"
                class="btn btn-primary btn-sm"
                :disabled="!canManualRaw || operationBusy"
                @click="captureRaw(rawCaptureSamples)"
              >
                <Zap :size="14" />
                {{ operationBusy ? "采集中…" : "手动抓拍振动" }}
              </button>
              <button
                type="button"
                class="btn btn-secondary btn-sm"
                :disabled="!canManualFeature || operationBusy"
                @click="captureFeature"
              >
                抓拍特征
              </button>
              <button
                type="button"
                class="btn btn-secondary btn-sm"
                :disabled="!displayBatch"
                @click="toggleFreeze"
              >
                <Play v-if="frozenBatch" :size="14" />
                <Pause v-else :size="14" />
                {{ frozenBatch ? "恢复实时" : "冻结画面" }}
              </button>
              <button
                type="button"
                class="btn btn-secondary btn-sm"
                :disabled="!displayBatch"
                @click="exportRawJson"
              >
                <Download :size="14" />
                导出 JSON
              </button>
            </div>
          </div>

          <div v-if="telemetry.rawInfo.streamError" class="banner banner-danger" style="margin-top: 10px">
            <AlertTriangle :size="15" />
            <span>原始振动流错误：{{ telemetry.rawInfo.streamError.message }}</span>
          </div>
        </div>

        <!-- Time Waveform + FFT Spectrum -->
        <div class="grid grid-2 signal-pair">
          <div class="card">
            <div class="card-header">
              <div>
                <h3>三轴原始振动时域波形</h3>
                <p class="card-subtitle">同一完整批次三轴加速度（m/s²），轴勾选与右侧频谱联动</p>
              </div>
            </div>
            <SignalChart
              v-model:hidden-series="hiddenAxes"
              :series="waveformSeries"
              :sample-rate="displayBatch?.sampleRate"
              mode="waveform"
              waveform-name="三轴原始振动波形"
              unit="m/s²"
              :height="270"
              analysis
              axis-controls
              :empty-text="!telemetry.online ? '传感器离线，请先检查通信诊断' : canManualRaw ? '等待完整振动波形，也可手动抓拍' : '等待完整振动波形批次'"
            />
          </div>

          <div class="card">
            <div class="card-header">
              <div>
                <h3>单边幅值频谱（Hann FFT）</h3>
                <p class="card-subtitle">仅对零丢包、零 CRC 错误的完整批次计算频谱</p>
              </div>
            </div>
            <SignalChart
              v-model:hidden-series="hiddenAxes"
              :series="spectrumSeries"
              :frequencies="fftResults?.x.frequencies"
              mode="spectrum"
              unit="m/s²"
              :height="270"
              analysis
              axis-controls
              :empty-text="!telemetry.online ? '恢复连接并取得完整批次后可查看频谱' : '等待完整振动批次后自动计算 FFT 频谱'"
            />
          </div>
        </div>

        <!-- Quick Live KPIs -->
        <div class="kpi-grid">
          <div class="kpi-card">
            <span class="kpi-label">温度</span>
            <span class="kpi-value mono">
              {{ formatNumber(telemetry.latestValues.temp?.value, 2) }} <small>°C</small>
            </span>
            <span class="kpi-foot">{{ telemetry.featureMeta.fresh ? "特征新鲜" : "等待特征刷新" }}</span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">三轴速度 RMS（X / Y / Z）</span>
            <span class="kpi-value mono" style="font-size: 1.15rem">
              {{ formatNumber(telemetry.latestValues.velocity_x_rms?.value, 2) }} /
              {{ formatNumber(telemetry.latestValues.velocity_y_rms?.value, 2) }} /
              {{ formatNumber(telemetry.latestValues.velocity_z_rms?.value, 2) }}
              <small>mm/s</small>
            </span>
            <span class="kpi-foot">10–1000 Hz 振动烈度</span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">三轴加速度 RMS</span>
            <span class="kpi-value mono" style="font-size: 1.15rem">
              {{ formatNumber(telemetry.latestValues.accel_x_rms?.value, 2) }} /
              {{ formatNumber(telemetry.latestValues.accel_y_rms?.value, 2) }} /
              {{ formatNumber(telemetry.latestValues.accel_z_rms?.value, 2) }}
              <small>m/s²</small>
            </span>
            <span class="kpi-foot">实时特征有效值</span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">主频峰值（X / Y / Z FFT）</span>
            <span class="kpi-value mono" style="font-size: 1.15rem">
              <template v-if="fftResults">
                {{ formatNumber(fftResults.x.peakFrequency, 1) }} /
                {{ formatNumber(fftResults.y.peakFrequency, 1) }} /
                {{ formatNumber(fftResults.z.peakFrequency, 1) }}
                <small>Hz</small>
              </template>
              <template v-else>—</template>
            </span>
            <span class="kpi-foot">
              {{ fftResults ? `分辨率 ${formatNumber(fftResults.x.resolution, 2)} Hz` : "等待完整振动批次" }}
            </span>
          </div>
        </div>

        <!-- GB/T Vibration Evaluations (if configured for this sensor) -->
        <div v-if="sensorSummary?.vibrationEvaluations.length" class="zone-grid">
          <VibrationZoneCard
            v-for="(ev, idx) in sensorSummary.vibrationEvaluations"
            :key="`${ev.standard}-${ev.channel}-${idx}`"
            :evaluation="ev"
          />
        </div>

        <!-- Recent Raw Waveform Driver History -->
        <div v-if="telemetry.rawInfo.history?.entries.length" class="card">
          <div class="card-header">
            <div>
              <h3>近期振动批次质量流水（驱动环形窗口）</h3>
              <p class="card-subtitle">
                序号 #{{ telemetry.rawInfo.history.firstSequence }} – #{{ telemetry.rawInfo.history.lastSequence }}
              </p>
            </div>
          </div>
          <div class="table-wrap">
            <table class="data-table">
              <thead>
                <tr>
                  <th>序号</th>
                  <th>批次 ID</th>
                  <th>触发方式</th>
                  <th>采样点数</th>
                  <th>采样率</th>
                  <th>分包数 / 耗时</th>
                  <th>质量异常 (缺序/CRC/错帧/错误码)</th>
                </tr>
              </thead>
              <tbody>
                <tr v-for="entry in telemetry.rawInfo.history.entries" :key="entry.sequence">
                  <td class="mono">#{{ entry.sequence }}</td>
                  <td class="mono">{{ entry.id }}</td>
                  <td>{{ entry.source === 2 ? "手动" : "自动" }}</td>
                  <td class="mono">{{ entry.publishedSamples }} / {{ entry.expectedSamples }}</td>
                  <td class="mono">{{ formatNumber(entry.samplingRateMillihz / 1000, 1) }} Hz</td>
                  <td class="mono">{{ entry.packets }} 包 · {{ entry.elapsedMs }} ms</td>
                  <td class="mono">
                    {{ entry.sequenceGaps }} / {{ entry.crcErrors }} / {{ entry.frameErrors }} / {{ entry.error }}
                  </td>
                </tr>
              </tbody>
            </table>
          </div>
        </div>
      </section>

      <!-- TAB 2: All Features -->
      <FeatureMonitorPanel
        v-else-if="activeTab === 'features'"
        :telemetry="telemetry"
        :operation-busy="operationBusy"
        @capture-feature="captureFeature"
        @open-history="(dt) => setTab('history', { dataType: dt })"
      />

      <!-- TAB 3: Sound Capture -->
      <SoundCapturePanel
        v-else-if="activeTab === 'sound'"
        :telemetry="telemetry"
        :sound-batch="capturedSoundBatch"
        :pending-sound="pendingSound"
        :capture-state="soundCaptureState"
        :capture-message="soundCaptureMessage"
        :operation-busy="operationBusy"
        @capture="captureSound(null)"
        @resume="(p) => captureSound(p)"
        @discard-pending="discardPendingSound"
      />

      <!-- TAB 4: Replay History -->
      <HistoryReplayPanel
        v-else-if="activeTab === 'history'"
        :sensor-id="telemetry.sensorId"
        :initial-data-type="initialHistoryDataType"
        :initial-start-us="initialHistoryStartUs"
        :initial-end-us="initialHistoryEndUs"
        :history-enabled="telemetry.serviceCapabilities.historyStorage"
      />

      <!-- TAB 5: Visual Composite Configuration + Advanced Raw IIO -->
      <SensorConfigPanel
        v-else-if="activeTab === 'config'"
        :telemetry="telemetry"
        :operation-busy="operationBusy"
        :last-operation="lastOperation"
        @submit-composite="(settings) => submitComposite(settings)"
        @submit-single="(k, v) => submitSingle(k, v)"
      />
    </template>
  </div>
</template>

<style scoped>
.workbench {
  display: flex;
  flex-direction: column;
  gap: 16px;
}
.wb-header {
  display: flex;
  flex-direction: column;
  gap: 10px;
}
.sensor-switcher {
  width: auto;
  min-width: 240px;
  font-weight: 600;
}
.state-strip {
  display: flex;
  flex-wrap: wrap;
  gap: 6px 18px;
  padding-top: 8px;
  border-top: 1px solid var(--border);
  font-size: 12px;
  color: var(--muted);
}
.state-strip strong {
  color: var(--text-secondary);
}
.zone-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(340px, 1fr));
  gap: 12px;
}
</style>
