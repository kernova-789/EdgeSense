<script setup lang="ts">
import { computed, onBeforeUnmount, ref, shallowRef, watch } from "vue";
import { useRoute } from "vue-router";
import { historyBatch, historyPlot, historyRecords, historySeries, historySlice, waveformChannels,
  type HistoryPlot, type HistoryRecord, type HistorySeries } from "../api/history";
import { computeSpectrum } from "../telemetry/fft";
import { formatTime } from "../domain";
import SignalChart from "./SignalChart.vue";

const props = defineProps<{ sensorId: string; staleAfterMs?: number }>();
const route = useRoute();
const toInput = (ms: number) => new Date(ms + 8 * 3600000).toISOString().slice(0, 19);
const toUs = (text: string) => Date.parse(`${text}+08:00`) * 1000;
const initialTime = (key: string, fallback: number) => {
  const us = Number(route.query[key]);
  return Number.isSafeInteger(us) && us > 0 ? us / 1000 : fallback;
};
const start = ref(toInput(initialTime("startUs", Date.now() - 3600000)));
const end = ref(toInput(initialTime("endUs", Date.now() + 1000)));
const gapSeconds = ref((props.staleAfterMs ?? 15000) / 1000);
const series = ref<HistorySeries[]>([]);
const selected = ref(0);
const plot = shallowRef<HistoryPlot>();
const rows = shallowRef<HistoryRecord[]>([]);
const cursor = ref<string | null>(null);
const chosen = shallowRef<HistoryRecord>();
const batch = shallowRef<HistoryRecord>();
const view = ref<"waveform" | "spectrum">("waveform");
const loading = ref(false);
const loadingBatch = ref(false);
const exporting = ref(false);
const error = ref("");
const exported = ref("");
let requestController: AbortController | undefined;
let batchController: AbortController | undefined;
let seriesController: AbortController | undefined;
const item = computed(() => series.value[selected.value]);
const message = (cause: unknown) => cause instanceof Error ? cause.message : String(cause);
const makeQuery = () => {
  const row = item.value;
  if (!row) return;
  const startUs = toUs(start.value), endUs = toUs(end.value);
  if (!Number.isSafeInteger(startUs) || !Number.isSafeInteger(endUs) || startUs < 0 || startUs >= endUs)
    throw new Error("请选择有效的开始和结束时间。");
  return { sensorId: row.sensorId, unit: row.unit, dataType: row.dataType, startUs, endUs };
};
const queried = shallowRef<ReturnType<typeof makeQuery>>();
const labels: Record<string, string> = {
  temp: "温度", feature_iio_scan: "特征扫描温度", vibration_waveform: "振动波形", vibration_iio_block: "振动波形",
  sound_waveform: "声音波形", raw_sound_iio: "声音波形",
};
const axisColors = ["#2478c5", "#bb7045", "#4b9568"];
const timestamp = (us: number) => formatTime(new Date(us / 1000).toISOString(), true);

async function loadSeries() {
  seriesController?.abort();
  const controller = seriesController = new AbortController();
  error.value = "";
  loading.value = true;
  series.value = [];
  try {
    const list = await historySeries(props.sensorId, controller.signal);
    if (controller.signal.aborted) return;
    series.value = list;
    selected.value = Math.max(0, list.findIndex(row => row.dataType === (route.query.dataType || "temp")));
    await loadWindow();
  } catch (cause) {
    if (!controller.signal.aborted) error.value = message(cause);
  } finally {
    if (!controller.signal.aborted) loading.value = false;
  }
}

async function loadWindow(more = false) {
  requestController?.abort();
  const controller = requestController = new AbortController();
  if (!more) {
    batchController?.abort();
    loadingBatch.value = false;
    plot.value = batch.value = chosen.value = undefined;
    rows.value = [];
    cursor.value = null;
    queried.value = undefined;
  }
  loading.value = true;
  error.value = "";
  exported.value = "";
  try {
    const query = more ? queried.value : makeQuery();
    if (!query) return;
    const intervalUs = Math.round(gapSeconds.value * 1_000_000);
    if (!Number.isSafeInteger(intervalUs) || intervalUs <= 0) throw new Error("缺口判定间隔须大于零。");
    const [graph, records] = await Promise.all([
      more ? Promise.resolve(undefined) : historyPlot(query, intervalUs, controller.signal),
      item.value?.blocks && item.value.dataType !== "feature_iio_scan"
        ? historyRecords(query, cursor.value, controller.signal) : undefined,
    ]);
    if (controller.signal.aborted) return;
    queried.value = query;
    if (graph) plot.value = graph;
    if (records) {
      rows.value = [...rows.value, ...records.items.filter(row => row.kind === "block")];
      cursor.value = records.nextCursor;
    }
  } catch (cause) {
    if (!controller.signal.aborted) error.value = message(cause);
  } finally {
    if (!controller.signal.aborted) loading.value = false;
  }
}

async function openBatch(row: HistoryRecord) {
  batchController?.abort();
  const controller = batchController = new AbortController();
  chosen.value = row;
  batch.value = undefined;
  error.value = "";
  loadingBatch.value = true;
  try {
    const result = await historyBatch(row, controller.signal);
    if (!controller.signal.aborted) batch.value = result;
  } catch (cause) {
    if (!controller.signal.aborted) error.value = message(cause);
  } finally {
    if (!controller.signal.aborted) loadingBatch.value = false;
  }
}

async function exportSlice() {
  if (!queried.value) return;
  exporting.value = true;
  exported.value = error.value = "";
  try {
    const result = await historySlice({ ...queried.value, fileName: `case-${props.sensorId}-${Date.now()}.sqlite` });
    exported.value = `已保存到设备 ${result.outputFile}`;
  } catch (cause) { error.value = message(cause); }
  finally { exporting.value = false; }
}

const buckets = computed(() => plot.value?.channels[0]?.buckets ?? []);
const timeline = computed(() => {
  const points: { time: number; bucket: number | null }[] = [];
  for (const [index, bucket] of buckets.value.entries()) {
    const time = (bucket.startUs + (bucket.endUs - bucket.startUs) / 2) / 1000;
    const previous = points.at(-1);
    if (previous && time > previous.time && plot.value!.gaps.some(gap => gap.startUs < time * 1000 && gap.endUs > previous.time * 1000))
      points.push({ time: (previous.time + time) / 2, bucket: null });
    points.push({ time, bucket: index });
  }
  return points;
});
const timestamps = computed(() => timeline.value.map(point => point.time));
const trends = computed(() => (plot.value?.channels ?? []).flatMap((channel, index) =>
  (["minimum", "maximum"] as const).map(key => ({ name: `${channel.channel} ${key === "minimum" ? "最小" : "最大"}`,
    color: axisColors[index], values: timeline.value.map(point => point.bucket === null ? NaN : channel.buckets[point.bucket]?.[key]?.value ?? NaN) }))));
const waveform = computed(() => batch.value ? waveformChannels(batch.value) : []);
const spectra = computed(() => view.value === "spectrum" && batch.value?.sampleRateHz ? waveform.value.flatMap(channel => {
  const result = computeSpectrum(channel.values, batch.value!.sampleRateHz!);
  return result ? [{ ...result, name: channel.name, unit: channel.unit }] : [];
}) : []);
const waveSeries = computed(() => waveform.value.map((channel, index) => ({ ...channel, color: axisColors[index] })));
const fftSeries = computed(() => spectra.value.map((item, index) => ({ name: item.name, values: item.amplitudes, color: axisColors[index] })));
watch(() => props.sensorId, () => { requestController?.abort(); batchController?.abort(); void loadSeries(); }, { immediate: true });
onBeforeUnmount(() => { seriesController?.abort(); requestController?.abort(); batchController?.abort(); });
</script>

<template>
  <section class="glass signal-panel history-panel">
    <div class="section-heading"><h2>历史回放</h2><button class="button secondary" :disabled="loading" @click="loadSeries">刷新系列</button></div>
    <form v-if="series.length" class="history-controls" @submit.prevent="loadWindow()">
      <label>指标<select v-model="selected" aria-label="历史指标" @change="loadWindow()"><option v-for="(row, index) in series" :key="`${row.dataType}/${row.unit}`" :value="index">{{ labels[row.dataType] || row.dataType }} · {{ row.unit }}</option></select></label>
      <label>开始时间（北京时间）<input v-model="start" type="datetime-local" step="1" required /></label>
      <label>结束时间（北京时间）<input v-model="end" type="datetime-local" step="1" required /></label>
      <label>缺口判定间隔（秒）<input v-model.number="gapSeconds" type="number" min="0.001" max="86400" step="any" required /></label>
      <button class="button" type="submit" :disabled="loading">{{ loading ? "查询中" : "查询" }}</button>
    </form>
    <p v-if="error" role="alert">{{ error }}</p>
    <p v-if="!series.length && !loading && !error">此测点暂无归档数据。</p>
    <template v-if="plot">
      <SignalChart :series="trends" :timestamps="timestamps" :unit="plot.channels[0]?.unit || ''" mode="history" empty-text="所选时间段没有可绘制的数据" />
      <p v-if="plot.gaps.length" class="small muted">所选时段有 {{ plot.gaps.length }} 处归档数据缺口。</p>
      <button class="button secondary" :disabled="exporting" @click="exportSlice">导出时段至设备</button>
      <p v-if="exported" role="status">{{ exported }}</p>
    </template>
    <div v-if="rows.length" class="history-controls">
      <label>原始波形批次<select :value="chosen?.id ?? ''" @change="openBatch(rows.find(row => row.id === ($event.target as HTMLSelectElement).value)!)"><option value="" disabled>请选择批次</option><option v-for="row in rows" :key="row.id" :value="row.id">{{ timestamp(row.timestampUs) }} · {{ row.sampleRateHz ?? '未知' }} Hz</option></select></label>
      <button v-if="cursor" class="button secondary" :disabled="loading" @click="loadWindow(true)">更多批次</button>
    </div>
    <p v-if="loadingBatch" role="status">正在读取完整批次</p>
    <template v-if="batch">
      <div class="history-controls" aria-label="波形显示方式">
        <button class="button secondary" :aria-pressed="view === 'waveform'" @click="view = 'waveform'">时域波形</button>
        <button class="button secondary" :aria-pressed="view === 'spectrum'" @click="view = 'spectrum'">频谱 FFT</button>
      </div>
      <SignalChart v-if="view === 'waveform'" :series="waveSeries" :sample-rate="batch.sampleRateHz ?? undefined" :unit="waveform[0]?.unit || ''" analysis />
      <template v-else>
        <SignalChart :series="fftSeries" :frequencies="spectra[0]?.frequencies" :unit="spectra[0]?.unit || ''" mode="spectrum" analysis empty-text="此批次无法计算频谱" />
        <p v-if="spectra.length" class="small muted">Hann 窗 · 分辨率 {{ spectra[0]!.resolution.toFixed(3) }} Hz · {{ spectra.map(s => `${s.name} 主峰 ${s.peakFrequency?.toFixed(2) ?? '—'} Hz`).join(' · ') }}</p>
      </template>
    </template>
  </section>
</template>

<style scoped>
.history-panel { display: grid; gap: 0.85rem; }
.history-controls { display: flex; align-items: end; flex-wrap: wrap; gap: 0.65rem; }
.history-controls label { display: grid; gap: 0.3rem; min-width: min(10rem, 100%); }
.history-controls select, .history-controls input { max-width: 100%; }
</style>
