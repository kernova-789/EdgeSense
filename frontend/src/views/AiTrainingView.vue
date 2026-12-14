<script setup lang="ts">
import { computed, ref, watch } from "vue";
import { useRouter } from "vue-router";
import { HardDriveDownload, CheckCircle2, RefreshCw, ArrowRight } from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import ModalDialog from "../components/ModalDialog.vue";
import { apiClient } from "../api/client";
import type { HistorySeries, ReplayEventsPage, SliceResult } from "../api/types";
import {
  handleWriteError,
  monitoringState,
  historyStatus,
  notify,
  refreshSystemStatus,
  snapshot,
} from "../store/appStore";
import {
  formatBytes,
  metricLabel,
  WORK_KIND_LABELS,
  formatTimestampUs,
  parseShanghaiDateTimeInputUs,
  toShanghaiDateTimeInput,
} from "../utils/format";

const router = useRouter();
const loading = ref(false);
const allSeries = ref<HistorySeries[]>([]);
const events30d = ref<ReplayEventsPage | null>(null);

// Export labeled training dataset slice modal (uses REAL POST /api/v1/history/slices!)
const exportModalOpen = ref(false);
const exportSensorId = ref("");
const exportStartInput = ref(toShanghaiDateTimeInput(Date.now() - 24 * 3600_000));
const exportEndInput = ref(toShanghaiDateTimeInput(Date.now()));
const exportFileName = ref("");
const exportBusy = ref(false);
const exportResult = ref<SliceResult | null>(null);

const historyEnabled = computed(() => Boolean(snapshot.value?.serviceCapabilities.historyStorage));
const exportSupported = computed(() => Boolean(historyStatus.value?.exportDirectory));

const sensorDatasets = computed(() => {
  const sensors = (snapshot.value?.sensors ?? []).filter(s => !selected.value || s.machineId === selected.value);
  const events = events30d.value?.items ?? [];
  return sensors.map((sensor) => {
    const series = allSeries.value.filter((s) => s.sensorId === sensor.id);
    const scalarRecords = series
      .filter((s) => s.blocks === 0)
      .reduce((acc, s) => acc + s.records, 0);
    const vibrationBlocks = series
      .filter((s) => s.dataType.includes("vibration"))
      .reduce((acc, s) => acc + s.blocks, 0);
    const soundBlocks = series
      .filter((s) => s.dataType.includes("sound"))
      .reduce((acc, s) => acc + s.blocks, 0);
    const startUs = series.length ? Math.min(...series.map((s) => s.startUs)) : 0;
    const endUs = series.length ? Math.max(...series.map((s) => s.endUs)) : 0;
    const sensorEvents = events.filter((e) => e.sensorId === sensor.id && !e.revoked && e.assessment === "normal");
    const confirmedLabels = sensorEvents.filter((e) => e.confirmed).length;
    return {
      sensor,
      seriesCount: series.length,
      scalarRecords,
      vibrationBlocks,
      soundBlocks,
      startUs,
      endUs,
      totalEvents: sensorEvents.length,
      confirmedLabels,
    };
  });
});

const selected = ref("");
const historyError = ref("");
const work = computed(() => (monitoringState.value?.work ?? []).filter(w => w.machineId === selected.value).reverse());
const current = computed(() => work.value[0]);
const steady = computed(() => work.value.filter(w => w.kind === "steady"));
const candidate = ref("");
const periodId = ref("");
const metric = ref("");
const startInput = ref("");
const endInput = ref("");
const saving = ref(false);
const options = computed(() => allSeries.value.filter(s => s.sensorId === candidate.value));
const period = computed(() => work.value.find(w => w.id === periodId.value));
const bounds = computed(() => {
  const w = period.value;
  const series = options.value.find(s => s.dataType === metric.value);
  const binding = monitoringState.value?.bindings[candidate.value];
  if (!series || !w || w.kind !== "steady" || !binding || binding.machineId !== w.machineId) return;
  const next = work.value[work.value.indexOf(w) - 1];
  const start = Math.max(series.startUs, binding.atUs ?? 0, w.atUs ?? Date.parse(w.at) * 1000);
  const end = Math.min(series.endUs, next ? (next.atUs ?? Date.parse(next.at) * 1000) : Infinity);
  // The picker displays whole seconds. Round inwards so no adjacent work period is included.
  const from = Math.ceil(start / 1e6) * 1000;
  const to = Math.floor(end / 1e6) * 1000;
  if (to > from) return { from: toShanghaiDateTimeInput(from), to: toShanghaiDateTimeInput(to) };
});
watch([candidate, periodId, metric], () => {
  startInput.value = bounds.value?.from ?? "";
  endInput.value = bounds.value?.to ?? "";
});

function markSample(sensorId: string) {
  candidate.value = sensorId;
  periodId.value = steady.value[0]?.id ?? "";
  metric.value = options.value.find(s => s.dataType === "velocity_x_rms")?.dataType ?? options.value[0]?.dataType ?? "";
}

async function submitSample() {
  const w = period.value;
  const range = bounds.value;
  const startUs = parseShanghaiDateTimeInputUs(startInput.value);
  const endUs = parseShanghaiDateTimeInputUs(endInput.value);
  if (!range || !w || !(endUs > startUs) || startInput.value < range.from || endInput.value > range.to) {
    notify("请选择稳态工况和归档范围内的有效时间段", "warn");
    return;
  }
  saving.value = true;
  try {
    const id = "sample-" + Date.now() + "-" + Math.random().toString(36).slice(2, 10);
    await apiClient.createHistoryEvent({
      id, requestId: id, sensorId: candidate.value, dataType: metric.value, startUs, endUs,
      assessment: "normal", severity: "info", eventType: "manual.baseline",
      description: [w.machineId, w.id, w.rpm + " RPM", w.loadPercent != null ? w.loadPercent + "% 负载" : ""].filter(Boolean).join(" · "),
      source: "edgesense.ui", actor: "operator", reason: "人工标记稳态样本，待复核",
    });
    candidate.value = "";
    notify("已登记待复核的正常样本，请在归档事件中核对证据并确认", "ok");
    await loadReadiness();
  } catch (err) {
    handleWriteError(err, "标记样本失败");
  } finally {
    saving.value = false;
  }
}

async function loadReadiness() {
  loading.value = true;
  historyError.value = "";
  try {
    if (!historyEnabled.value) return;
    const endUs = Date.now() * 1000 + 60_000_000;
    const startUs = Math.max(0, endUs - 30 * 86400 * 1_000_000);
    const [seriesRes, eventsRes] = await Promise.allSettled([
      apiClient.historySeries(),
      apiClient.historyEvents({ startUs, endUs, lifecycle: "active", limit: 200 }),
    ]);
    allSeries.value = seriesRes.status === "fulfilled" ? seriesRes.value : [];
    events30d.value = eventsRes.status === "fulfilled" ? eventsRes.value : null;
    if (seriesRes.status === "rejected" || eventsRes.status === "rejected") {
      historyError.value = "部分历史数据读取失败，请检查存储状态后刷新。";
    }
  } finally {
    loading.value = false;
  }
}

function openExportDataset(sensorId: string, startUs?: number, endUs?: number) {
  exportSensorId.value = sensorId;
  const now = Date.now();
  exportStartInput.value = toShanghaiDateTimeInput(
    startUs && startUs > 0 ? Math.floor(startUs / 1000) : now - 24 * 3600_000,
  );
  exportEndInput.value = toShanghaiDateTimeInput(
    endUs && endUs > 0 ? Math.ceil(endUs / 1000) + 1000 : now,
  );
  const stamp = new Date().toISOString().replace(/[:.]/g, "-").slice(0, 19);
  exportFileName.value = `train-${sensorId}-${stamp}.sqlite`;
  exportResult.value = null;
  exportModalOpen.value = true;
}

async function submitDatasetExport() {
  const startUs = parseShanghaiDateTimeInputUs(exportStartInput.value);
  const endUs = parseShanghaiDateTimeInputUs(exportEndInput.value);
  if (!exportFileName.value.trim() || !Number.isFinite(startUs) || !Number.isFinite(endUs) || endUs <= startUs) {
    notify("请检查导出文件名与时间范围", "warn");
    return;
  }
  exportBusy.value = true;
  try {
    exportResult.value = await apiClient.exportHistorySlice({
      fileName: exportFileName.value.trim(),
      startUs,
      endUs,
      sensorId: exportSensorId.value,
      includeEvents: true,
      buildAggregates: true,
    });
    notify(
      `带标注训练切片已导出：${exportResult.value.recordsExported} 条记录 / ${exportResult.value.eventsExported} 条事件`,
      "ok",
    );
  } catch (err) {
    handleWriteError(err, "导出训练切片失败");
  } finally {
    exportBusy.value = false;
  }
}

void refreshSystemStatus(false);
watch(historyEnabled, () => void loadReadiness(), { immediate: true });
watch(() => snapshot.value?.machines[0]?.id, id => {
  if (id && !selected.value) selected.value = id;
}, { immediate: true });
</script>

<template>
  <div class="stack">
    <section class="card condition-tools">
      <div class="row-between">
        <div class="row">
          <label for="training-machine">当前电机</label>
          <select id="training-machine" v-model="selected">
            <option value="">全部测点</option>
            <option v-for="m in snapshot?.machines" :key="m.id" :value="m.id">{{ m.name }}</option>
          </select>
        </div>
        <div class="row">
          <RouterLink v-if="snapshot?.serviceCapabilities.assetManagement" class="btn btn-secondary"
            :to="{path:'/machines', query: { id:selected || undefined }}">登记工况</RouterLink>
          <RouterLink v-if="historyEnabled" class="btn btn-primary" to="/events?tab=replay&range=30">复核归档事件</RouterLink>
        </div>
      </div>
      <div class="condition-stats" v-if="selected">
        <span>最新登记 <b>{{ current ? WORK_KIND_LABELS[current.kind] : '未登记' }}</b></span>
        <span>实际转速 <b>{{ current?.rpm ? current.rpm + ' RPM' : '—' }}</b></span>
        <span>负载 <b>{{ current?.loadPercent != null ? current.loadPercent + '%' : '—' }}</b></span>
        <span>稳态记录 <b>{{ steady.length }} 次</b></span>
      </div>
      <p class="console-hint">登记不同转速和负载下的稳态工况，回放核对后分段标记正常样本。当前支持样本整理与导出，尚未计算学习基线或故障概率。</p>
    </section>
    <p v-if="historyError" class="banner banner-danger" role="alert">{{ historyError }}</p>

    <section class="card">
      <div class="card-header">
        <div>
          <h2>测点样本</h2>
          <p class="card-subtitle">正常标记统计近 30 天{{ events30d?.hasMore ? '的前 200 条有效事件，可在归档页查看全部' : '的有效事件' }}。同一工况可标记多段。</p>
        </div>
        <button type="button" class="btn btn-secondary btn-sm" :disabled="loading" @click="loadReadiness">
          <RefreshCw :size="14" :class="{ spin: loading }" />
          刷新统计
        </button>
      </div>

      <div v-if="!historyEnabled" class="empty-state">
        当前未开启历史存储，无法标记样本。
      </div>
      <div v-else-if="sensorDatasets.length === 0" class="empty-state">暂无测点，请先在电机台账中绑定传感器。</div>
      <div v-else class="table-wrap">
        <table class="data-table">
          <thead>
            <tr>
              <th>传感器 / 测点</th>
              <th>特征条数</th>
              <th>振动 / 声音块</th>
              <th>正常标记</th>
              <th>操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="row in sensorDatasets" :key="row.sensor.id">
              <td>
                <strong>{{ row.sensor.name }}</strong>
                <div class="mono small muted">
                  {{ row.sensor.id }} · {{ row.sensor.port }} · {{ row.sensor.model.toUpperCase() }}
                </div>
                <div class="small muted" v-if="row.startUs">{{ formatTimestampUs(row.startUs) }} 起</div>
                <div class="small muted" v-else>{{ historyError ? '归档状态未知' : '无历史归档' }}</div>
              </td>
              <td class="mono">{{ row.scalarRecords.toLocaleString() }}</td>
              <td class="mono">{{ row.vibrationBlocks }} / {{ row.soundBlocks }}</td>
              <td>
                <StatusBadge v-if="events30d" :tone="row.confirmedLabels > 0 ? 'ok' : 'neutral'">
                  已确认 {{ row.confirmedLabels }} / {{ row.totalEvents }}
                </StatusBadge>
                <span v-else>—</span>
              </td>
              <td>
                <div class="row" style="gap: 6px">
                  <button type="button" class="btn btn-primary btn-sm"
                    :disabled="!selected || !steady.length || !row.seriesCount || loading"
                    @click="markSample(row.sensor.id)">标记正常样本</button>
                  <button
                    type="button"
                    class="btn btn-secondary btn-sm"
                    :disabled="!exportSupported || row.seriesCount === 0"
                    :title="
                      exportSupported
                        ? '导出包含原始数据与事件标注的独立 SQLite 训练切片'
                        : '需在后端配置 storage.exportDirectory'
                    "
                    @click="openExportDataset(row.sensor.id, row.startUs, row.endUs)"
                  >
                    <HardDriveDownload :size="13" />
                    导出切片
                  </button>
                  <button
                    type="button"
                    class="btn btn-secondary btn-sm"
                    @click="
                      router.push({
                        name: 'sensor-workbench',
                        params: { id: row.sensor.id },
                        query: { tab: 'history' },
                      })
                    "
                  >
                    回放
                    <ArrowRight :size="13" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>

    <ModalDialog :open="!!candidate" title="标记正常样本" :subtitle="snapshot?.sensors.find(s => s.id === candidate)?.name"
      @close="!saving && (candidate = '')">
      <div class="port-form">
        <label>已登记的稳态工况
          <select v-model="periodId">
            <option v-for="w in steady" :key="w.id" :value="w.id">
              {{ w.rpm }} RPM · {{ w.loadPercent != null ? w.loadPercent + '% 负载' : '负载未填' }} · {{ formatTimestampUs(w.atUs) }}
            </option>
          </select>
        </label>
        <label style="grid-column:1/-1">数据指标
          <select v-model="metric">
            <option v-for="s in options" :key="s.dataType + s.unit" :value="s.dataType">{{ metricLabel(s.dataType) }} ({{ s.unit }})</option>
          </select>
        </label>
        <template v-if="bounds">
          <label>起始时间（北京时间）<input v-model="startInput" type="datetime-local" step="1" :min="bounds.from" :max="bounds.to" /></label>
          <label>结束时间（北京时间）<input v-model="endInput" type="datetime-local" step="1" :min="bounds.from" :max="bounds.to" /></label>
          <p class="console-hint">默认取当前测点绑定、稳态工况与归档时间的交集。请排除停机、异常及数据缺失时段。保存后仍需人工复核。</p>
        </template>
        <p v-else class="banner banner-info">此工况下暂无重叠的完整秒级区间。请切换工况、指标或刷新归档统计。</p>
      </div>
      <template #footer>
        <button class="btn btn-secondary" :disabled="saving" @click="candidate = ''">取消</button>
        <button class="btn btn-primary" :disabled="!bounds || saving" @click="submitSample">保存待复核样本</button>
      </template>
    </ModalDialog>
    <!-- Export Labeled Training Slice Modal -->
    <ModalDialog
      :open="exportModalOpen"
      title="导出带标注训练数据集切片 (.sqlite)"
      subtitle="导出指定时段内的原始数据和关联事件，供离线分析。"
      @close="exportModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>导出文件名（输出至 {{ historyStatus?.exportDirectory }}）</label>
          <input v-model="exportFileName" type="text" class="mono" />
        </div>
        <div class="grid grid-2">
          <div class="field">
            <label>起始时间（北京时间）</label>
            <input v-model="exportStartInput" type="datetime-local" step="1" class="mono" />
          </div>
          <div class="field">
            <label>结束时间（北京时间）</label>
            <input v-model="exportEndInput" type="datetime-local" step="1" class="mono" />
          </div>
        </div>
        <div v-if="exportResult" class="banner banner-ok">
          <CheckCircle2 :size="16" />
          <div class="mono small">
            <strong>训练切片导出完成</strong><br />
            文件：{{ exportResult.outputFile }}<br />
            记录数：{{ exportResult.recordsExported }} · 标注事件数：{{ exportResult.eventsExported }} ·
            大小：{{ formatBytes(exportResult.fileBytes) }}
          </div>
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="exportModalOpen = false">关闭</button>
        <button type="button" class="btn btn-primary" :disabled="exportBusy" @click="submitDatasetExport">
          <HardDriveDownload :size="14" />
          {{ exportBusy ? "正在打包切片…" : "执行导出" }}
        </button>
      </template>
    </ModalDialog>
  </div>
</template>

<style scoped>
.condition-tools { display: grid; gap: 16px; }
.condition-tools select { width: auto; max-width: 100%; }
.condition-stats { display: grid; grid-template-columns: repeat(auto-fit,minmax(142px,1fr)); gap: 10px; }
.condition-stats span {
  display: grid;
  gap: 4px;
  padding: 12px;
  background: var(--surface-soft);
  border-radius: 12px;
  color: var(--text-secondary);
  font-size: 13px;
}
.condition-stats b { font-size: 18px; color: var(--text); }
</style>
