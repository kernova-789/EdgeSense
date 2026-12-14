<script setup lang="ts">
import { computed } from "vue";
import { Mic, Download, RotateCcw, Trash2, AlertTriangle, Radio } from "lucide-vue-next";
import SignalChart from "./SignalChart.vue";
import StatusBadge from "./StatusBadge.vue";
import { computeSpectrum } from "../telemetry/fft";
import { soundCsv, type PendingSoundCapture } from "../telemetry/sound";
import { validSoundBatch, type SensorTelemetry, type SoundBatch } from "../telemetry/types";
import { downloadJson, downloadTextFile, formatNumber, formatTime } from "../utils/format";

const props = defineProps<{
  telemetry: SensorTelemetry;
  soundBatch: SoundBatch | null;
  pendingSound: PendingSoundCapture | null;
  captureState: "idle" | "running" | "succeeded" | "failed";
  captureMessage: string;
  operationBusy: boolean;
}>();

const emit = defineEmits<{
  capture: [];
  resume: [pending: PendingSoundCapture];
  discardPending: [];
}>();

const activeBatch = computed(() => {
  if (props.soundBatch && validSoundBatch(props.soundBatch)) return props.soundBatch;
  if (props.telemetry.soundBatch && validSoundBatch(props.telemetry.soundBatch)) {
    return props.telemetry.soundBatch;
  }
  return null;
});

const canCapture = computed(
  () =>
    props.telemetry.model === "xyzs" &&
    props.telemetry.online &&
    props.telemetry.serviceCapabilities.soundCapture &&
    props.telemetry.deviceCapabilities.soundCapture.available,
);

const waveformSeries = computed(() =>
  activeBatch.value
    ? [{ name: "声音原始计数", color: "var(--signal-4)", values: activeBatch.value.samples }]
    : [],
);

const spectrum = computed(() =>
  activeBatch.value
    ? computeSpectrum(activeBatch.value.samples, activeBatch.value.sampleRate)
    : null,
);

const spectrumSeries = computed(() =>
  spectrum.value
    ? [{ name: "声音幅值谱", color: "var(--signal-1)", values: spectrum.value.amplitudes }]
    : [],
);

const soundStats = computed(() => {
  const b = activeBatch.value;
  if (!b) return null;
  let min = Infinity;
  let max = -Infinity;
  let sumSq = 0;
  for (const s of b.samples) {
    if (s < min) min = s;
    if (s > max) max = s;
    sumSq += s * s;
  }
  const rms = Math.sqrt(sumSq / b.samples.length);
  return { min, max, peakToPeak: max - min, rms };
});

function exportCsv() {
  if (!activeBatch.value) return;
  downloadTextFile(
    `${props.telemetry.sensorId}-${activeBatch.value.id}.csv`,
    soundCsv(props.telemetry.sensorId, activeBatch.value),
    "text/csv;charset=utf-8",
  );
}

function exportJson() {
  if (!activeBatch.value) return;
  downloadJson(`${props.telemetry.sensorId}-${activeBatch.value.id}.json`, activeBatch.value);
}
</script>

<template>
  <div class="sound-panel">
    <div v-if="telemetry.model !== 'xyzs'" class="banner banner-info">
      <AlertTriangle :size="16" />
      <span>当前传感器型号为 <code>{{ telemetry.model }}</code>，硬件不含独立声音通道（仅 <code>xyzs</code> 支持声音采集）。</span>
    </div>

    <template v-else>
      <!-- Control & Status Header -->
      <div class="card control-card">
        <div class="row-between" style="flex-wrap: wrap; gap: 12px">
          <div class="status-cluster">
            <StatusBadge :tone="telemetry.soundInfo.streaming ? 'ok' : 'neutral'" dot :pulse="telemetry.soundInfo.streaming">
              {{ telemetry.soundInfo.streaming ? "自动声音流已启用" : "按需手动声音采集" }}
            </StatusBadge>
            <StatusBadge v-if="telemetry.soundInfo.busy || captureState === 'running'" tone="info" dot pulse>
              正在采集 4096 点 @ 16 kHz
            </StatusBadge>
            <span v-if="activeBatch" class="meta-text">
              最新批次 <code>{{ activeBatch.id }}</code> · {{ formatTime(activeBatch.at, true) }} ·
              {{ activeBatch.source === "manual" ? "手动抓拍" : "自动流" }}
            </span>
          </div>

          <div class="btn-row">
            <button
              type="button"
              class="btn btn-primary"
              :disabled="!canCapture || operationBusy || captureState === 'running'"
              @click="emit('capture')"
            >
              <Mic :size="15" />
              {{ captureState === "running" ? "声音采集中…" : "采集单批声音（4096 点）" }}
            </button>
            <button
              type="button"
              class="btn btn-secondary"
              :disabled="!activeBatch"
              @click="exportCsv"
            >
              <Download :size="14" />
              导出 CSV
            </button>
            <button
              type="button"
              class="btn btn-secondary"
              :disabled="!activeBatch"
              @click="exportJson"
            >
              <Download :size="14" />
              导出 JSON
            </button>
          </div>
        </div>

        <div v-if="telemetry.soundInfo.streamError" class="banner banner-danger" style="margin-top: 12px">
          <AlertTriangle :size="16" />
          <span>声音流异常：{{ telemetry.soundInfo.streamError.message }}</span>
        </div>

        <div
          v-if="pendingSound && captureState !== 'running'"
          class="banner banner-warn"
          style="margin-top: 12px; justify-content: space-between"
        >
          <span>
            检测到上次未确认完成的声音采集请求（{{ formatTime(pendingSound.submittedAt) }}），可安全续查原任务结果而不会重复触发。
          </span>
          <div class="btn-row">
            <button type="button" class="btn btn-secondary btn-sm" @click="emit('resume', pendingSound)">
              <RotateCcw :size="13" />
              续查结果
            </button>
            <button type="button" class="btn btn-ghost btn-sm" @click="emit('discardPending')">
              <Trash2 :size="13" />
              忽略
            </button>
          </div>
        </div>

        <div
          v-if="captureMessage"
          class="banner"
          :class="captureState === 'failed' ? 'banner-danger' : captureState === 'succeeded' ? 'banner-ok' : 'banner-info'"
          style="margin-top: 12px"
        >
          <Radio :size="15" />
          <span>{{ captureMessage }}</span>
        </div>
      </div>

      <!-- Waveform + FFT charts -->
      <div class="charts-grid signal-pair">
        <div class="card">
          <div class="card-header">
            <div>
              <h3 class="card-title">声音时域波形</h3>
              <p class="card-subtitle">4096 点无压缩 16 kHz 原始整数计数（支持局部放大与纵轴锁定）</p>
            </div>
          </div>
          <div class="card-body">
            <SignalChart
              :series="waveformSeries"
              :sample-rate="activeBatch?.sampleRate"
              mode="waveform"
              waveform-name="声音原始波形"
              unit="count"
              :height="260"
              analysis
              empty-text="尚未收到完整声音批次；点击上方按钮手动采集，或在设备配置中开启声音流"
            />
          </div>
        </div>

        <div class="card">
          <div class="card-header">
            <div>
              <h3 class="card-title">声音频谱（单边 Hann FFT）</h3>
              <p class="card-subtitle">去直流均值后计算 0–8000 Hz 单边幅值谱</p>
            </div>
          </div>
          <div class="card-body">
            <SignalChart
              :series="spectrumSeries"
              :frequencies="spectrum?.frequencies"
              mode="spectrum"
              unit="count"
              :height="260"
              analysis
              empty-text="收到完整 4096 点声音批次后自动计算频谱"
            />
          </div>
        </div>
      </div>

      <!-- KPI summary row -->
      <div v-if="activeBatch && soundStats" class="kpi-grid">
        <div class="kpi-card">
          <span class="kpi-label">采样率与点数</span>
          <span class="kpi-value mono">16 kHz / 4096 点</span>
          <span class="kpi-sub">单批时长 256 ms · 64 包</span>
        </div>
        <div class="kpi-card">
          <span class="kpi-label">计数 RMS / 峰峰值</span>
          <span class="kpi-value mono">{{ formatNumber(soundStats.rms, 1) }}</span>
          <span class="kpi-sub">峰峰值 {{ formatNumber(soundStats.peakToPeak, 0) }} count</span>
        </div>
        <div class="kpi-card">
          <span class="kpi-label">主频峰值（Hann FFT）</span>
          <span class="kpi-value mono">
            {{ spectrum?.peakFrequency != null ? `${formatNumber(spectrum.peakFrequency, 1)} Hz` : "—" }}
          </span>
          <span class="kpi-sub">
            频率分辨率 {{ spectrum ? `${formatNumber(spectrum.resolution, 2)} Hz` : "—" }}
          </span>
        </div>
        <div class="kpi-card">
          <span class="kpi-label">帧完整度与校验</span>
          <span class="kpi-value">
            <StatusBadge tone="ok" dot>零丢包 / 零 CRC 错</StatusBadge>
          </span>
          <span class="kpi-sub mono">时钟源：{{ activeBatch.sourceClock }}</span>
        </div>
      </div>

      <!-- Recent sound batch history -->
      <div v-if="telemetry.soundInfo.history?.entries.length" class="card">
        <div class="card-header">
          <div>
            <h3 class="card-title">近期声音批次记录（驱动环形窗口）</h3>
            <p class="card-subtitle">
              序号 #{{ telemetry.soundInfo.history.firstSequence }} – #{{ telemetry.soundInfo.history.lastSequence }}
            </p>
          </div>
        </div>
        <div class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>序号</th>
                <th>批次 ID</th>
                <th>来源</th>
                <th>点数</th>
                <th>分包数</th>
                <th>耗时</th>
                <th>异常统计 (缺序/CRC/错帧/错误码)</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="entry in telemetry.soundInfo.history.entries" :key="entry.sequence">
                <td class="mono">#{{ entry.sequence }}</td>
                <td class="mono">{{ entry.id }}</td>
                <td>{{ entry.source === 2 ? "手动" : "自动" }}</td>
                <td class="mono">{{ entry.publishedSamples }} / {{ entry.expectedSamples }}</td>
                <td class="mono">{{ entry.packets }}</td>
                <td class="mono">{{ entry.elapsedMs }} ms</td>
                <td class="mono">
                  {{ entry.sequenceGaps }} / {{ entry.crcErrors }} / {{ entry.frameErrors }} / {{ entry.error }}
                </td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </template>
  </div>
</template>

<style scoped>
.sound-panel {
  display: flex;
  flex-direction: column;
  gap: 16px;
}
.control-card {
  padding: 14px 16px;
}
.status-cluster {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px 12px;
}
.meta-text {
  font-size: 13px;
  color: var(--muted);
}
.btn-row {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px;
}
.charts-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(420px, 1fr));
  gap: 16px;
}
@media (max-width: 520px) {
  .charts-grid {
    grid-template-columns: 1fr;
  }
}
</style>
