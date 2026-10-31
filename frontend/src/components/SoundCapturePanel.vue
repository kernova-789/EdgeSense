<script setup lang="ts">
import { computed } from "vue";
import { iioWriteReason } from "../capabilities";
import { downloadJson } from "../store";
import { computeSpectrum } from "../telemetry/fft";
import { soundCsv } from "../telemetry/sound";
import { validSoundBatch, type IioOperation, type SensorTelemetry } from "../telemetry/types";
import SignalChart from "./SignalChart.vue";
import SoundStatusPanel from "./SoundStatusPanel.vue";

const props = defineProps<{
  telemetry: SensorTelemetry;
  displayed: SensorTelemetry;
  busy: boolean;
  connected: boolean;
  pending: boolean;
  frozen: boolean;
  operation: IioOperation | null;
  now: number;
}>();
const emit = defineEmits<{ capture: []; resume: [] }>();
const batch = computed(() => validSoundBatch(props.displayed.soundBatch) ? props.displayed.soundBatch : null);
const spectrum = computed(() => batch.value ? computeSpectrum(batch.value.samples, batch.value.sampleRate) : null);
const waveformSeries = computed(() => [{ name: "声音计数", values: batch.value?.samples || [] }]);
const spectrumSeries = computed(() => [{ name: "声音幅值", values: spectrum.value?.amplitudes || [] }]);
const reason = computed(() => {
  if (props.telemetry.model !== "xyzs") return "此型号不支持声音采集。";
  if (props.telemetry.source === "mock") return "演示模式不生成声音采集结果，请连接已启用声音采集的设备服务。";
  const unavailable = iioWriteReason(props.telemetry, "feature/sensor_sound_capture");
  if (unavailable) return unavailable;
  if (!props.connected) return "连接或设备状态尚未确认，请先刷新状态。";
  if (!props.telemetry.deviceGeneration) return "设备代次尚未确认，请先刷新状态。";
  return "";
});
const age = computed(() => batch.value ? Math.max(0, (props.now - Date.parse(batch.value.at)) / 1000) : null);
const historical = computed(() => props.frozen || !props.connected || (age.value !== null && age.value > 15));
function exportJson() {
  if (!batch.value) return;
  downloadJson(`edgesense-sound-${batch.value.id}.json`, {
    schemaVersion: 1, sensorId: props.displayed.sensorId, simulated: false,
    exportedAt: new Date().toISOString(), frozen: props.frozen, soundBatch: batch.value,
    note: "未标定的原始计数。at 是服务确认完成的时间，横轴为批内相对时间，不是逐点 UTC。",
  });
}
function exportCsv() {
  if (!batch.value) return;
  const url = URL.createObjectURL(new Blob([soundCsv(props.displayed.sensorId, batch.value)], { type: "text/csv;charset=utf-8" }));
  const link = document.createElement("a");
  link.href = url;
  link.download = `edgesense-sound-${batch.value.id}.csv`;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
</script>

<template>
  <section class="glass signal-panel" aria-label="声音单批采集">
    <div class="section-heading">
      <div>
        <span class="eyebrow">SOUND CAPTURE</span>
        <h2>声音单批采集</h2>
        <p class="small muted">一次 4096 点 · 16000 Hz · 名义覆盖 256 ms。任务完成后才发布完整批次。</p>
      </div>
      <button class="button primary" :disabled="busy || pending || !!reason" :title="reason" @click="emit('capture')">
        {{ busy ? "正在采集声音" : "采集一批声音" }}
      </button>
    </div>
    <p v-if="reason" class="small text-amber">{{ reason }}</p>
    <div v-if="telemetry.soundCaptureWaitingCleanup" class="notice warning" role="alert">
      声音触发仍在内核中收尾；任务超时不表示触发已取消。等待收流和配置恢复完成后才能再次采集。
    </div>
    <div v-if="pending && !busy" class="notice warning" role="alert">
      上次采集结果尚未确认。查询会沿用原请求编号，不会提交新的采集动作。
      <button class="button secondary" @click="emit('resume')">查询上次采集结果</button>
    </div>
    <p v-if="operation?.key === 'feature/sensor_sound_capture'" class="small" role="status">{{ operation.message }}</p>
    <p v-if="batch" class="small" :class="{ 'text-amber': historical }">
      {{ historical ? "历史批次" : "最近完整批次" }}{{ frozen ? " · 画面已冻结" : "" }} ·
      完成于 {{ batch.at }} · {{ age?.toFixed(1) }} 秒前 · {{ batch.id }}
    </p>
    <p v-else class="notice">尚无通过完整性检查的声音批次。未采集或失败时不会补零生成波形。</p>
    <SignalChart analysis waveform-name="原始声音波形" :series="waveformSeries"
      :sample-rate="batch?.sampleRate" mode="waveform" unit="count" :height="248"
      empty-text="等待完整的 4096 点声音批次" />
    <h3>声音单边幅值谱</h3>
    <p class="small muted">去均值、Hann 窗后的单边峰值幅度，单位 count。未进行声压标定，不表示 Pa 或 dB SPL。</p>
    <SignalChart analysis :series="spectrumSeries"
      :frequencies="spectrum?.frequencies" :sample-rate="batch?.sampleRate" mode="spectrum" unit="count" :height="228"
      empty-text="仅完整批次参与频谱计算" />
    <div class="page-toolbar">
      <button class="button secondary" :disabled="!batch" @click="exportJson">导出声音 JSON</button>
      <button class="button secondary" :disabled="!batch" @click="exportCsv">导出声音 CSV</button>
    </div>
    <p v-if="batch" class="small muted">源时间戳时钟：{{ batch.sourceClock }}；IIO 时间戳 {{ batch.firstIioTimestampNs }}～{{ batch.lastIioTimestampNs }} ns。
      这些是主机推送时间，不是传感器逐点采样时间。图表可降采样显示，导出保留全部 4096 点。</p>
    <p class="small muted">声音采集会暂时协调同一设备的模式与 buffer，并在收尾恢复。关闭页面不会取消已经受理的设备任务。</p>
  </section>
  <SoundStatusPanel :telemetry="telemetry" />
</template>
