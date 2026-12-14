<script setup lang="ts">
import { computed, ref, watch } from "vue";
import {
  Search,
  RefreshCw,
  HardDriveDownload,
  AlertTriangle,
  Eye,
  Database,
  Download,
} from "lucide-vue-next";
import SignalChart from "./SignalChart.vue";
import StatusBadge from "./StatusBadge.vue";
import ModalDialog from "./ModalDialog.vue";
import { apiClient } from "../api/client";
import {
  extractWaveformChannels,
  type HistoryPlot,
  type HistoryRecord,
  type HistorySeries,
  type SliceResult,
} from "../api/types";
import { computeSpectrum } from "../telemetry/fft";
import { handleWriteError, historyStatus, notify } from "../store/appStore";
import {
  downloadJson,
  formatBytes,
  formatNumber,
  formatTimestampUs,
  metricLabel,
  parseShanghaiDateTimeInputUs,
  toShanghaiDateTimeInput,
} from "../utils/format";

const props = defineProps<{
  sensorId: string;
  initialDataType?: string;
  initialStartUs?: number;
  initialEndUs?: number;
  historyEnabled: boolean;
}>();

const PRESETS = [
  { key: "5m", label: "近 5 分钟", ms: 5 * 60_000 },
  { key: "15m", label: "近 15 分钟", ms: 15 * 60_000 },
  { key: "1h", label: "近 1 小时", ms: 60 * 60_000 },
  { key: "6h", label: "近 6 小时", ms: 6 * 3600_000 },
  { key: "24h", label: "近 24 小时", ms: 24 * 3600_000 },
  { key: "all", label: "系列全范围", ms: 0 },
] as const;

const seriesList = ref<HistorySeries[]>([]);
const selectedSeriesKey = ref("");
const activePreset = ref<string>("1h");
const startInput = ref(toShanghaiDateTimeInput(Date.now() - 3600_000));
const endInput = ref(toShanghaiDateTimeInput(Date.now()));

const loadingCatalog = ref(false);
const loadingData = ref(false);
const errorText = ref("");

const plot = ref<HistoryPlot | null>(null);
const records = ref<HistoryRecord[]>([]);
const recordsHasMore = ref(false);
const recordsNextCursor = ref<string | null>(null);
const loadingMoreRecords = ref(false);

const inspectedBatch = ref<HistoryRecord | null>(null);
const inspectingId = ref<string | null>(null);

// Slice export modal
const sliceModalOpen = ref(false);
const sliceFileName = ref("");
const sliceIncludeEvents = ref(true);
const sliceBuildAggregates = ref(true);
const sliceBusy = ref(false);
const lastSliceResult = ref<SliceResult | null>(null);

let abortCtrl: AbortController | undefined;

const selectedSeries = computed(
  () =>
    seriesList.value.find((s) => `${s.dataType}|${s.unit}` === selectedSeriesKey.value) ??
    seriesList.value[0] ??
    null,
);

const isBlockSeries = computed(() => (selectedSeries.value?.blocks ?? 0) > 0);

const exportEnabled = computed(() => Boolean(historyStatus.value?.exportDirectory));

function applyPreset(key: string) {
  activePreset.value = key;
  const preset = PRESETS.find((p) => p.key === key);
  if (!preset) return;
  if (preset.ms === 0 && selectedSeries.value) {
    startInput.value = toShanghaiDateTimeInput(Math.floor(selectedSeries.value.startUs / 1000));
    endInput.value = toShanghaiDateTimeInput(Math.ceil(selectedSeries.value.endUs / 1000) + 1000);
  } else {
    const end = selectedSeries.value
      ? Math.max(Date.now(), Math.ceil(selectedSeries.value.endUs / 1000) + 1000)
      : Date.now();
    startInput.value = toShanghaiDateTimeInput(end - (preset.ms || 3600_000));
    endInput.value = toShanghaiDateTimeInput(end);
  }
  void queryHistory();
}

async function loadCatalog() {
  if (!props.historyEnabled || !props.sensorId) return;
  loadingCatalog.value = true;
  errorText.value = "";
  try {
    const list = await apiClient.historySeries(props.sensorId);
    seriesList.value = list;
    if (list.length === 0) {
      selectedSeriesKey.value = "";
      plot.value = null;
      records.value = [];
      return;
    }
    const preferred =
      (props.initialDataType && list.find((s) => s.dataType === props.initialDataType)) ||
      list.find((s) => `${s.dataType}|${s.unit}` === selectedSeriesKey.value) ||
      list.find((s) => s.dataType === "temp") ||
      list[0]!;
    selectedSeriesKey.value = `${preferred.dataType}|${preferred.unit}`;

    if (props.initialStartUs && props.initialEndUs && props.initialEndUs > props.initialStartUs) {
      activePreset.value = "custom";
      startInput.value = toShanghaiDateTimeInput(Math.floor(props.initialStartUs / 1000));
      endInput.value = toShanghaiDateTimeInput(Math.ceil(props.initialEndUs / 1000));
    } else {
      const endMs = Math.ceil(preferred.endUs / 1000) + 1000;
      const startMs = Math.max(Math.floor(preferred.startUs / 1000), endMs - 3600_000);
      startInput.value = toShanghaiDateTimeInput(startMs);
      endInput.value = toShanghaiDateTimeInput(endMs);
    }
    await queryHistory();
  } catch (err) {
    errorText.value = err instanceof Error ? err.message : "加载历史指标目录失败";
  } finally {
    loadingCatalog.value = false;
  }
}

async function queryHistory() {
  const s = selectedSeries.value;
  if (!s) return;
  const startUs = parseShanghaiDateTimeInputUs(startInput.value);
  const endUs = parseShanghaiDateTimeInputUs(endInput.value);
  if (!Number.isFinite(startUs) || !Number.isFinite(endUs) || endUs <= startUs) {
    errorText.value = "请设置合法的起止时间（结束时间须晚于开始时间）。";
    return;
  }

  abortCtrl?.abort();
  const ctrl = new AbortController();
  abortCtrl = ctrl;
  loadingData.value = true;
  errorText.value = "";
  inspectedBatch.value = null;

  try {
    const [plotRes, recRes] = await Promise.all([
      apiClient.historyPlot(
        { sensorId: s.sensorId, dataType: s.dataType, unit: s.unit, startUs, endUs },
        0,
        360,
        ctrl.signal,
      ),
      apiClient.historyRecords(
        {
          sensorId: s.sensorId,
          dataType: s.dataType,
          unit: s.unit,
          startUs,
          endUs,
          order: "desc",
          includePayload: false,
          limit: 60,
        },
        ctrl.signal,
      ),
    ]);
    if (!ctrl.signal.aborted) {
      plot.value = plotRes;
      records.value = recRes.items;
      recordsHasMore.value = recRes.hasMore;
      recordsNextCursor.value = recRes.nextCursor;
    }
  } catch (err) {
    if (!ctrl.signal.aborted) {
      errorText.value = err instanceof Error ? err.message : "查询历史回放数据失败";
    }
  } finally {
    if (abortCtrl === ctrl) {
      abortCtrl = undefined;
      loadingData.value = false;
    }
  }
}

async function loadMoreRecords() {
  const s = selectedSeries.value;
  if (!s || !recordsNextCursor.value || loadingMoreRecords.value) return;
  const startUs = parseShanghaiDateTimeInputUs(startInput.value);
  const endUs = parseShanghaiDateTimeInputUs(endInput.value);
  loadingMoreRecords.value = true;
  try {
    const next = await apiClient.historyRecords({
      sensorId: s.sensorId,
      dataType: s.dataType,
      unit: s.unit,
      startUs,
      endUs,
      order: "desc",
      includePayload: false,
      limit: 60,
      cursor: recordsNextCursor.value,
    });
    records.value = [...records.value, ...next.items];
    recordsHasMore.value = next.hasMore;
    recordsNextCursor.value = next.nextCursor;
  } catch (err) {
    notify(err instanceof Error ? err.message : "加载更多历史记录失败", "danger");
  } finally {
    loadingMoreRecords.value = false;
  }
}

async function inspectBatch(row: HistoryRecord) {
  if (row.kind !== "block") return;
  inspectingId.value = row.id;
  try {
    inspectedBatch.value = await apiClient.historyBatch(row);
  } catch (err) {
    notify(err instanceof Error ? err.message : "加载波形批次失败", "danger");
  } finally {
    inspectingId.value = null;
  }
}

const plotChart = computed(() => {
  const p = plot.value;
  if (!p || !p.channels.length) {
    return {
      timestamps: [] as number[],
      series: [] as Array<{ name: string; color?: string; values: number[] }>,
      unit: "",
      multiChannel: false,
    };
  }

  // Multi-channel waveforms (e.g. x / y / z vibration blocks) plot every returned channel
  if (p.channels.length > 1) {
    const primary = p.channels[0]!;
    const palette = ["var(--signal-1)", "var(--signal-2)", "var(--signal-3)", "var(--signal-4)"];
    const indices: number[] = [];
    const timestamps: number[] = [];
    for (let i = 0; i < primary.buckets.length; i += 1) {
      const b = primary.buckets[i]!;
      const hasAny = p.channels.some((c) => c.buckets[i]?.minimum || c.buckets[i]?.maximum);
      if (!hasAny) continue;
      const ts = Math.round(((b.minimum?.timestampUs ?? b.startUs) + (b.maximum?.timestampUs ?? b.endUs)) / 2000);
      if (timestamps.length > 0 && ts <= timestamps[timestamps.length - 1]!) continue;
      timestamps.push(ts);
      indices.push(i);
    }
    const series = p.channels.map((ch, idx) => ({
      name: `${ch.channel.toUpperCase()} 轴包络峰值`,
      color: palette[idx % palette.length],
      values: indices.map((bi) => {
        const b = ch.buckets[bi];
        if (!b) return NaN;
        if (b.maximum && b.minimum) {
          return Math.abs(b.maximum.value) >= Math.abs(b.minimum.value)
            ? b.maximum.value
            : b.minimum.value;
        }
        return b.maximum?.value ?? b.minimum?.value ?? NaN;
      }),
    }));
    return { timestamps, series, unit: primary.unit, multiChannel: true };
  }

  const primary = p.channels[0]!;
  const timestamps: number[] = [];
  const minValues: number[] = [];
  const maxValues: number[] = [];

  for (const b of primary.buckets) {
    if (!b.minimum && !b.maximum) continue;
    const ts = Math.round(((b.minimum?.timestampUs ?? b.startUs) + (b.maximum?.timestampUs ?? b.endUs)) / 2000);
    if (timestamps.length > 0 && ts <= timestamps[timestamps.length - 1]!) continue;
    timestamps.push(ts);
    minValues.push(b.minimum ? b.minimum.value : NaN);
    maxValues.push(b.maximum ? b.maximum.value : NaN);
  }

  const sameMinMax = minValues.every((v, idx) => Object.is(v, maxValues[idx]));
  const series = sameMinMax
    ? [{ name: `${metricLabel(selectedSeries.value?.dataType || "")}`, color: "var(--signal-1)", values: maxValues }]
    : [
        { name: "区间最大值 (Max)", color: "var(--signal-2)", values: maxValues },
        { name: "区间最小值 (Min)", color: "var(--signal-1)", values: minValues },
      ];
  return { timestamps, series, unit: primary.unit, multiChannel: false };
});

const inspectedChannels = computed(() =>
  inspectedBatch.value ? extractWaveformChannels(inspectedBatch.value) : [],
);

const inspectedWaveformSeries = computed(() =>
  inspectedChannels.value.map((ch, idx) => ({
    name: `${ch.name.toUpperCase()} 轴`,
    color: ["var(--signal-1)", "var(--signal-2)", "var(--signal-3)"][idx % 3],
    values: ch.values,
  })),
);

const inspectedSpectrum = computed(() => {
  const rate = inspectedBatch.value?.sampleRateHz;
  if (!rate || !inspectedChannels.value.length) return null;
  const results = inspectedChannels.value
    .map((ch, idx) => {
      const sp = computeSpectrum(ch.values, rate);
      return sp
        ? {
            name: `${ch.name.toUpperCase()} 轴频谱`,
            color: ["var(--signal-1)", "var(--signal-2)", "var(--signal-3)"][idx % 3],
            values: sp.amplitudes,
            frequencies: sp.frequencies,
            peakFrequency: sp.peakFrequency,
          }
        : null;
    })
    .filter((x): x is NonNullable<typeof x> => x !== null);
  return results.length ? results : null;
});

function openSliceModal() {
  const stamp = new Date().toISOString().replace(/[:.]/g, "-").slice(0, 19);
  sliceFileName.value = `slice-${props.sensorId}-${stamp}.sqlite`;
  lastSliceResult.value = null;
  sliceModalOpen.value = true;
}

async function submitSliceExport() {
  const startUs = parseShanghaiDateTimeInputUs(startInput.value);
  const endUs = parseShanghaiDateTimeInputUs(endInput.value);
  if (!sliceFileName.value.trim()) {
    notify("请填写合法的导出文件名", "warn");
    return;
  }
  sliceBusy.value = true;
  try {
    const res = await apiClient.exportHistorySlice({
      fileName: sliceFileName.value.trim(),
      startUs,
      endUs,
      sensorId: props.sensorId,
      includeEvents: sliceIncludeEvents.value,
      buildAggregates: sliceBuildAggregates.value,
    });
    lastSliceResult.value = res;
    notify(`切片导出完成：${res.recordsExported} 条记录 (${formatBytes(res.fileBytes)})`, "ok");
  } catch (err) {
    handleWriteError(err, "切片导出失败");
  } finally {
    sliceBusy.value = false;
  }
}

watch(
  () => [props.sensorId, props.initialDataType, props.historyEnabled] as const,
  () => {
    if (props.historyEnabled) void loadCatalog();
  },
  { immediate: true },
);
</script>

<template>
  <div class="history-panel">
    <div v-if="!historyEnabled" class="banner banner-info">
      <Database :size="16" />
      <span>后端未启用 Replay SQLite 历史存储（<code>storage.enabled = false</code>）。</span>
    </div>

    <template v-else>
      <!-- Query Toolbar -->
      <div class="card query-card">
        <div class="preset-row">
          <div class="preset-pills">
            <button
              v-for="p in PRESETS"
              :key="p.key"
              type="button"
              class="pill-btn"
              :class="{ active: activePreset === p.key }"
              @click="applyPreset(p.key)"
            >
              {{ p.label }}
            </button>
          </div>
          <div class="btn-row">
            <button
              type="button"
              class="btn btn-secondary btn-sm"
              :disabled="loadingCatalog"
              @click="loadCatalog"
            >
              <RefreshCw :size="14" />
              刷新目录
            </button>
            <button
              type="button"
              class="btn btn-secondary btn-sm"
              :disabled="!exportEnabled || !selectedSeries"
              :title="
                exportEnabled
                  ? '将当前传感器的所选时间段导出为独立 SQLite 切片文件'
                  : '服务端未配置 storage.exportDirectory'
              "
              @click="openSliceModal"
            >
              <HardDriveDownload :size="14" />
              导出时段切片
            </button>
          </div>
        </div>

        <div class="query-grid">
          <div class="field">
            <label>历史指标 / 波形系列（共 {{ seriesList.length }} 条）</label>
            <select
              v-model="selectedSeriesKey"
              class="select"
              :disabled="seriesList.length === 0"
              @change="queryHistory"
            >
              <option v-if="seriesList.length === 0" value="">暂无历史存储系列</option>
              <option
                v-for="s in seriesList"
                :key="`${s.dataType}|${s.unit}`"
                :value="`${s.dataType}|${s.unit}`"
              >
                {{ metricLabel(s.dataType) }} ({{ s.unit || "无单位" }}) · {{ s.records.toLocaleString() }} 条{{
                  s.blocks > 0 ? ` [${s.blocks} 波形块]` : ""
                }}
              </option>
            </select>
          </div>

          <div class="field">
            <label>开始时间（北京时间）</label>
            <input
              v-model="startInput"
              type="datetime-local"
              step="1"
              class="input mono"
              @change="activePreset = 'custom'"
            />
          </div>

          <div class="field">
            <label>结束时间（北京时间）</label>
            <input
              v-model="endInput"
              type="datetime-local"
              step="1"
              class="input mono"
              @change="activePreset = 'custom'"
            />
          </div>

          <div class="field" style="justify-content: flex-end">
            <label>&nbsp;</label>
            <button
              type="button"
              class="btn btn-primary"
              :disabled="loadingData || !selectedSeries"
              @click="queryHistory"
            >
              <Search :size="15" />
              {{ loadingData ? "查询中…" : "查询回放" }}
            </button>
          </div>
        </div>

        <p v-if="errorText" class="banner banner-danger" style="margin: 12px 0 0">
          <AlertTriangle :size="16" />
          <span>{{ errorText }}</span>
        </p>
      </div>

      <!-- Trend / Envelope Plot -->
      <div class="card">
        <div class="card-header">
          <div>
            <h3 class="card-title">
              历史包络曲线 · {{ selectedSeries ? metricLabel(selectedSeries.dataType) : "未选择" }}
            </h3>
            <p class="card-subtitle">
              <template v-if="plot">
                扫描 {{ plot.recordsScanned.toLocaleString() }} 条记录 / 访问
                {{ plot.samplesVisited.toLocaleString() }} 采样点 ·
                {{ plot.gaps.length ? `存在 ${plot.gaps.length} 段采集间隔` : "时间连续无明显断档" }}
              </template>
              <template v-else>选择指标和时间范围后展示服务端保峰降采样结果</template>
            </p>
          </div>
          <StatusBadge v-if="selectedSeries" :tone="isBlockSeries ? 'info' : 'ok'">
            {{ isBlockSeries ? "波形块系列" : "标量特征系列" }}
          </StatusBadge>
        </div>
        <div class="card-body">
          <SignalChart
            :series="plotChart.series"
            :timestamps="plotChart.timestamps"
            mode="history"
            :unit="plotChart.unit"
            :height="240"
            analysis
            :axis-controls="plotChart.multiChannel"
            empty-text="所选时间窗口内无历史数据，请调整时间范围或选择其他指标"
          />
          <div v-if="plot?.gaps.length" class="gap-strip">
            <span class="small muted">检测到 {{ plot.gaps.length }} 段采集断档：</span>
            <span v-for="(g, gi) in plot.gaps.slice(0, 6)" :key="gi" class="gap-chip mono">
              {{ formatTimestampUs(g.startUs, false) }} ~ {{ formatTimestampUs(g.endUs, false) }}
            </span>
          </div>
        </div>
      </div>

      <!-- Inline Inspected Waveform Batch (Waveform + FFT) -->
      <div v-if="inspectedBatch" class="card inspect-card">
        <div class="card-header">
          <div>
            <h3 class="card-title">
              波形批次深度回放 · <code>{{ inspectedBatch.id }}</code>
            </h3>
            <p class="card-subtitle">
              采集时刻 {{ formatTimestampUs(inspectedBatch.timestampUs) }} · 采样率
              {{ formatNumber(inspectedBatch.sampleRateHz, 1) }} Hz ·
              {{ inspectedBatch.sampleCount }} 点 · {{ inspectedBatch.channelCount }} 通道 ·
              {{ formatBytes(inspectedBatch.blockBytes) }}
            </p>
          </div>
          <div class="btn-row">
            <button
              type="button"
              class="btn btn-secondary btn-sm"
              @click="downloadJson(`${sensorId}-${inspectedBatch.id}.json`, inspectedBatch)"
            >
              <Download :size="14" />
              导出批次 JSON
            </button>
            <button type="button" class="btn btn-secondary btn-sm" @click="inspectedBatch = null">
              收起波形
            </button>
          </div>
        </div>
        <div class="card-body inspect-charts">
          <SignalChart
            :series="inspectedWaveformSeries"
            :sample-rate="inspectedBatch.sampleRateHz ?? undefined"
            mode="waveform"
            :waveform-name="metricLabel(inspectedBatch.dataType)"
            :unit="inspectedChannels[0]?.unit || inspectedBatch.unit"
            :height="240"
            analysis
            axis-controls
          />
          <SignalChart
            v-if="inspectedSpectrum"
            :series="inspectedSpectrum"
            :frequencies="inspectedSpectrum[0]?.frequencies"
            mode="spectrum"
            :unit="inspectedChannels[0]?.unit || inspectedBatch.unit"
            :height="240"
            analysis
            axis-controls
          />
        </div>
      </div>

      <!-- Records Table -->
      <div class="card">
        <div class="card-header">
          <div>
            <h3 class="card-title">明细记录列表（最新在前，共显示 {{ records.length }} 条）</h3>
            <p class="card-subtitle">
              {{ isBlockSeries ? "点击任意波形批次行的「查看波形与频谱」可展开完整时域与 FFT 分析" : "按时间倒序展示入库标量记录" }}
              {{ recordsHasMore ? "（当前窗口记录更多，可缩小时间段精准检索）" : "" }}
            </p>
          </div>
        </div>
        <div v-if="records.length === 0" class="empty-state">
          当前查询条件下没有历史明细记录。
        </div>
        <div v-else class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>采集时间</th>
                <th>类型</th>
                <th>数值 / 批次规模</th>
                <th>来源</th>
                <th>批次编号</th>
                <th v-if="isBlockSeries">操作</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="row in records" :key="row.id">
                <td class="mono">{{ formatTimestampUs(row.timestampUs) }}</td>
                <td>
                  <StatusBadge :tone="row.kind === 'block' ? 'info' : 'neutral'">
                    {{ row.kind === "block" ? "波形块" : "标量" }}
                  </StatusBadge>
                </td>
                <td class="mono">
                  <template v-if="row.kind === 'block'">
                    {{ formatNumber(row.sampleRateHz, 1) }} Hz · {{ formatBytes(row.blockBytes) }}
                  </template>
                  <template v-else>
                    <strong>{{ formatNumber(row.value, 3) }}</strong> {{ row.unit }}
                  </template>
                </td>
                <td>{{ row.source }}</td>
                <td class="mono">{{ row.batchId || row.id }}</td>
                <td v-if="isBlockSeries">
                  <button
                    v-if="row.kind === 'block'"
                    type="button"
                    class="btn btn-secondary btn-sm"
                    :disabled="inspectingId === row.id"
                    @click="inspectBatch(row)"
                  >
                    <Eye :size="14" />
                    {{ inspectingId === row.id ? "加载中…" : "查看波形与频谱" }}
                  </button>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
        <div v-if="recordsHasMore" class="load-more-bar">
          <button
            type="button"
            class="btn btn-secondary btn-sm"
            :disabled="loadingMoreRecords"
            @click="loadMoreRecords"
          >
            {{ loadingMoreRecords ? "正在加载下一页…" : "加载更多历史记录（游标分页）" }}
          </button>
        </div>
      </div>
    </template>

    <!-- Slice Export Modal -->
    <ModalDialog
      :open="sliceModalOpen"
      title="导出 Replay 离线切片 (.sqlite)"
      subtitle="将当前传感器在所选时间范围内的原始数据与事件打包为独立可移植 SQLite 数据库"
      @close="sliceModalOpen = false"
    >
      <div class="form-stack">
        <div class="field">
          <label>导出文件名（输出至 {{ historyStatus?.exportDirectory }}）</label>
          <input v-model="sliceFileName" type="text" class="input mono" />
        </div>
        <div class="kv-row">
          <span>传感器 / 时间段</span>
          <strong class="mono">{{ sensorId }} · {{ startInput }} ~ {{ endInput }}</strong>
        </div>
        <label class="checkbox-line">
          <input v-model="sliceIncludeEvents" type="checkbox" />
          <span>同时包含该时段内的评估事件与告警归档记录</span>
        </label>
        <label class="checkbox-line">
          <input v-model="sliceBuildAggregates" type="checkbox" />
          <span>自动生成多级聚合索引以加速离线回放</span>
        </label>

        <div v-if="lastSliceResult" class="banner banner-ok">
          <div>
            <strong>切片已生成并校验完成</strong>
            <div class="mono" style="font-size: 12px; margin-top: 4px">
              文件：{{ lastSliceResult.outputFile }}<br />
              记录数：{{ lastSliceResult.recordsExported }} · 事件数：{{ lastSliceResult.eventsExported }} ·
              大小：{{ formatBytes(lastSliceResult.fileBytes) }}
            </div>
          </div>
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="sliceModalOpen = false">关闭</button>
        <button type="button" class="btn btn-primary" :disabled="sliceBusy" @click="submitSliceExport">
          <HardDriveDownload :size="15" />
          {{ sliceBusy ? "正在生成切片…" : "执行导出" }}
        </button>
      </template>
    </ModalDialog>
  </div>
</template>

<style scoped>
.history-panel {
  display: flex;
  flex-direction: column;
  gap: 16px;
}
.query-card {
  padding: 14px 16px;
}
.preset-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 10px;
  margin-bottom: 12px;
}
.preset-pills {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}
.pill-btn {
  padding: 5px 11px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  color: var(--text-secondary);
  font-size: 12px;
  font-weight: 500;
  cursor: pointer;
}
.pill-btn.active {
  background: var(--accent-soft);
  border-color: var(--accent-border);
  color: var(--accent);
  font-weight: 600;
}
.btn-row {
  display: flex;
  gap: 8px;
}
.query-grid {
  display: grid;
  grid-template-columns: minmax(220px, 1.4fr) minmax(190px, 1fr) minmax(190px, 1fr) auto;
  gap: 10px 12px;
  align-items: end;
}
@media (max-width: 960px) {
  .query-grid {
    grid-template-columns: 1fr 1fr;
  }
}
@media (max-width: 560px) {
  .query-grid {
    grid-template-columns: 1fr;
  }
}
.inspect-charts {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(380px, 1fr));
  gap: 16px;
}
.form-stack {
  display: flex;
  flex-direction: column;
  gap: 12px;
}
.kv-row {
  display: flex;
  justify-content: space-between;
  gap: 10px;
  font-size: 12px;
  color: var(--muted);
  padding: 8px 10px;
  border-radius: var(--radius-sm);
  background: var(--bg-subtle);
}
.checkbox-line {
  display: flex;
  align-items: center;
  gap: 8px;
  font-size: 13px;
  color: var(--text);
  cursor: pointer;
}
.gap-strip {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 6px;
  margin-top: 10px;
  padding-top: 10px;
  border-top: 1px dashed var(--border);
}
.gap-chip {
  font-size: 11px;
  padding: 2px 8px;
  border-radius: 4px;
  background: var(--warn-soft);
  border: 1px solid var(--warn-border);
  color: var(--warn);
}
.load-more-bar {
  display: flex;
  justify-content: center;
  padding: 12px 0 2px;
}
</style>
