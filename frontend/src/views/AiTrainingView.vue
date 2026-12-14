<script setup lang="ts">
import { computed, onMounted, ref } from "vue";
import { useRouter } from "vue-router";
import {
  BrainCircuit,
  Database,
  HardDriveDownload,
  Cpu,
  Layers,
  CheckCircle2,
  RefreshCw,
  ArrowRight,
  Info,
  ShieldCheck,
} from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import ModalDialog from "../components/ModalDialog.vue";
import { apiClient } from "../api/client";
import type { HistorySeries, ReplayEventsPage, SliceResult } from "../api/types";
import {
  handleWriteError,
  historyStatus,
  notify,
  refreshSystemStatus,
  snapshot,
} from "../store/appStore";
import {
  formatBytes,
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

const aiBackendReady = computed(() => Boolean(snapshot.value?.serviceCapabilities.aiTraining));
const historyEnabled = computed(() => Boolean(snapshot.value?.serviceCapabilities.historyStorage));
const exportSupported = computed(() => Boolean(historyStatus.value?.exportDirectory));

const sensorDatasets = computed(() => {
  const sensors = snapshot.value?.sensors ?? [];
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
    const sensorEvents = events.filter((e) => e.sensorId === sensor.id && !e.revoked);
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

const totalConfirmedLabels = computed(
  () => events30d.value?.summary.confirmed ?? 0,
);
const totalBlocks = computed(() =>
  allSeries.value.reduce((acc, s) => acc + s.blocks, 0),
);

async function loadReadiness() {
  loading.value = true;
  try {
    await refreshSystemStatus(false);
    if (!historyEnabled.value) return;
    const endUs = Date.now() * 1000 + 60_000_000;
    const startUs = Math.max(0, endUs - 30 * 86400 * 1_000_000);
    const [seriesRes, eventsRes] = await Promise.allSettled([
      apiClient.historySeries(),
      apiClient.historyEvents({ startUs, endUs, lifecycle: "active", limit: 200 }),
    ]);
    if (seriesRes.status === "fulfilled") allSeries.value = seriesRes.value;
    if (eventsRes.status === "fulfilled") events30d.value = eventsRes.value;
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

onMounted(() => {
  void loadReadiness();
});
</script>

<template>
  <div class="stack">
    <!-- Honest Backend Capability Status Banner -->
    <div class="banner" :class="aiBackendReady ? 'banner-ok' : 'banner-info'">
      <Info :size="17" />
      <div>
        <template v-if="aiBackendReady">
          <strong>RK3588 端侧 AI 增量训练服务已上线</strong>
          <span>——可直接基于 Replay 归档库启动端侧增量微调与模型版本管理。</span>
        </template>
        <template v-else>
          <strong>后端 AI 训练服务尚未接入（数据与标注闭环已就绪）</strong>：
          当前页面直接对接真实 Replay SQLite 历史库与事件标注库，支持盘点各传感器可用于增量学习的特征/波形样本，并一键导出带事件标注的
          <code>.sqlite</code> 训练集切片；待后端新增 <code>/api/v1/ai/*</code> 接口后即可原地解锁端侧增量迭代任务。
        </template>
      </div>
    </div>

    <!-- Real Replay Dataset Readiness KPIs -->
    <section class="kpi-grid">
      <div class="kpi-card">
        <span class="kpi-label">
          <span>端侧 AI 引擎状态</span>
          <BrainCircuit :size="15" />
        </span>
        <span class="kpi-value" style="font-size: 1.05rem; margin-top: 2px">
          <StatusBadge :tone="aiBackendReady ? 'ok' : 'neutral'" dot>
            {{ aiBackendReady ? "已连接端侧训练服务" : "等待后端开放 /api/v1/ai" }}
          </StatusBadge>
        </span>
        <span class="kpi-foot">目标平台：RK3588 (A76 CPU + 6 TOPS NPU)</span>
      </div>

      <div class="kpi-card">
        <span class="kpi-label">
          <span>Replay 已归档记录</span>
          <Database :size="15" />
        </span>
        <span class="kpi-value mono">
          {{ historyStatus ? historyStatus.ledger.insertedRecords.toLocaleString() : "0" }}
        </span>
        <span class="kpi-foot">含 {{ totalBlocks.toLocaleString() }} 个原始振动/声音波形块</span>
      </div>

      <div class="kpi-card">
        <span class="kpi-label">
          <span>已确认标注事件（30天）</span>
          <ShieldCheck :size="15" />
        </span>
        <span class="kpi-value mono">{{ totalConfirmedLabels }}</span>
        <span class="kpi-foot">
          有效事件共 {{ events30d?.summary.active ?? 0 }} 条 ·
          <a href="" @click.prevent="router.push({ path: '/events', query: { tab: 'replay' } })">去人工复核标注</a>
        </span>
      </div>

      <div class="kpi-card">
        <span class="kpi-label">
          <span>可用硬盘空间（经验池）</span>
          <HardDriveDownload :size="15" />
        </span>
        <span class="kpi-value mono">
          {{ historyStatus ? formatBytes(historyStatus.space.freeBytes) : "—" }}
        </span>
        <span class="kpi-foot">支持本地回放缓冲区防止灾难性遗忘</span>
      </div>
    </section>

    <!-- Per-Sensor Training Corpus Readiness Table -->
    <section class="card">
      <div class="card-header">
        <div>
          <h2>各传感器 Replay 训练语料就绪度</h2>
          <p class="card-subtitle">
            实时汇总每个传感器的标量特征、高采样率波形块及人工确认事件标注，支持一键导出带标注训练切片
          </p>
        </div>
        <button type="button" class="btn btn-secondary btn-sm" :disabled="loading" @click="loadReadiness">
          <RefreshCw :size="14" :class="{ spin: loading }" />
          刷新语料统计
        </button>
      </div>

      <div v-if="!historyEnabled" class="empty-state">
        请先在后端开启 Replay SQLite 历史存储（<code>storage.enabled = true</code>）以积累端侧增量训练语料。
      </div>
      <div v-else-if="sensorDatasets.length === 0" class="empty-state">暂无配置传感器。</div>
      <div v-else class="table-wrap">
        <table class="data-table">
          <thead>
            <tr>
              <th>传感器 / 测点</th>
              <th>标量特征条数</th>
              <th>振动 / 声音波形块</th>
              <th>人工确认标注</th>
              <th>可用样本时间跨度</th>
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
              </td>
              <td class="mono">{{ row.scalarRecords.toLocaleString() }}</td>
              <td class="mono">{{ row.vibrationBlocks }} / {{ row.soundBlocks }}</td>
              <td>
                <StatusBadge :tone="row.confirmedLabels > 0 ? 'ok' : 'neutral'">
                  已确认 {{ row.confirmedLabels }} / 共 {{ row.totalEvents }}
                </StatusBadge>
              </td>
              <td class="mono small muted">
                <template v-if="row.startUs > 0">
                  {{ formatTimestampUs(row.startUs) }} → {{ formatTimestampUs(row.endUs, false) }}
                </template>
                <template v-else>暂无历史归档</template>
              </td>
              <td>
                <div class="row" style="gap: 6px">
                  <button
                    type="button"
                    class="btn btn-primary btn-sm"
                    :disabled="!exportSupported || row.seriesCount === 0"
                    :title="
                      exportSupported
                        ? '导出包含原始数据与事件标注的独立 SQLite 训练切片'
                        : '需在后端配置 storage.exportDirectory'
                    "
                    @click="openExportDataset(row.sensor.id, row.startUs, row.endUs)"
                  >
                    <HardDriveDownload :size="13" />
                    导出训练切片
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
                    查看数据
                    <ArrowRight :size="13" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>

    <!-- RK3588 On-Device Incremental Learning Architecture Blueprint -->
    <section class="card">
      <div class="card-header">
        <div>
          <h3>
            <Cpu :size="16" />
            RK3588 端侧增量学习落地路线（实测调研结论）
          </h3>
          <p class="card-subtitle">
            RK3588 RKNPU (6 TOPS) 仅支持前向推理不支持反向传播；端侧增量训练应采用「NPU/特征前向 + A76 CPU 轻量增量更新 + Replay 经验回放」混合架构
          </p>
        </div>
      </div>

      <div class="arch-grid">
        <div class="arch-card recommended">
          <div class="row-between">
            <strong>阶段一（推荐首选）：冻结表征 + CPU 轻量增量头</strong>
            <StatusBadge tone="ok">秒级更新 · 零重编</StatusBadge>
          </div>
          <p>
            对 29 项温振声特征或冻结 NPU 编码器提取的波形 Embedding，在 RK3588 4×Cortex-A76 CPU 上运行
            <strong>增量马氏距离（Incremental Mahalanobis）/ 自编码器瓶颈头 / 原型库 / 线性分类头</strong>。
          </p>
          <ul>
            <li>新工况到达或人工确认正常/异常后 <strong>1–10 秒</strong> 完成本地更新；</li>
            <li>无需重新编译 <code>.rknn</code>，推理仍保持毫秒级且内存可控；</li>
            <li>支持按机器工况（RPM/负载）分桶维护健康基线，避免换工况误报。</li>
          </ul>
        </div>

        <div class="arch-card">
          <div class="row-between">
            <strong>阶段二（深度迭代）：A76 CPU 微调 + 板端 RKNN 重编译</strong>
            <StatusBadge tone="info">分钟级 · 全端侧</StatusBadge>
          </div>
          <p>
            利用 RK3588 8 核 CPU 运行 <strong>ONNX Runtime Training / PyTorch (aarch64)</strong> 微调轻量
            1D-CNN / 声谱图自编码器，再调用 <strong>rknn-toolkit2 v2.3.0+ (aarch64 wheel)</strong> 原地将 ONNX 转为量化 <code>.rknn</code>。
          </p>
          <ul>
            <li>全流程 100% 跑在 RK3588 板端，无需外部 PC 或云端回传；</li>
            <li>训练作为低优先级后台任务执行（<code>nice/cpuset</code> 限核），绝不抢占 RS485 采集线程；</li>
            <li>需在离线验证集通过 AUC/误报率门限后才原子切换线上模型版本。</li>
          </ul>
        </div>

        <div class="arch-card">
          <div class="row-between">
            <strong>防遗忘机制：直接复用 Replay SQLite 经验池</strong>
            <StatusBadge tone="ok">现已具备底座</StatusBadge>
          </div>
          <p>
            每次端侧增量迭代直接从 1TB 硬盘上的 <strong>EdgeSense Replay SQLite</strong> 按比例抽取历史已确认的“正常基线 + 历史故障事件区间”与新样本混合回放。
          </p>
          <ul>
            <li>天然对接「告警与事件」页的人工确认、修订与备注；</li>
            <li>严格绑定设备 <code>machineId + 稳态工况</code>，过滤停机/换传感器过渡段；</li>
            <li>所有模型版本保留评估报告与一键回滚能力。</li>
          </ul>
        </div>
      </div>

      <details class="api-preview">
        <summary>
          <Layers :size="14" />
          <span>前端已预留对接的未来后端 AI 接口契约（<code>/api/v1/ai/*</code>）</span>
        </summary>
        <div class="api-list mono small">
          <div><code>GET  /api/v1/ai/models</code> — 列出各传感器已部署与候选模型版本、架构（Mahalanobis/AE/RKNN）、基线工况与验证指标</div>
          <div><code>POST /api/v1/ai/jobs</code> — 提交端侧增量训练任务（绑定 sensorId、Replay 起止区间/事件集、算法类型、CPU 核数上限）</div>
          <div><code>GET  /api/v1/ai/jobs/:id</code> — 轮询训练进度、Loss 曲线、验证误报率与生成模型工件</div>
          <div><code>POST /api/v1/ai/models/:id/activate</code> — 原子切换/回滚线上推理模型（复用操作员 Bearer 鉴权与操作审计）</div>
        </div>
      </details>
    </section>

    <!-- Export Labeled Training Slice Modal -->
    <ModalDialog
      :open="exportModalOpen"
      title="导出带标注训练数据集切片 (.sqlite)"
      subtitle="调用真实 POST /api/v1/history/slices，自动打包指定时段原始特征/波形及人工确认事件标注"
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
.arch-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(290px, 1fr));
  gap: 14px;
}
.arch-card {
  padding: 15px 16px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  display: flex;
  flex-direction: column;
  gap: 8px;
}
.arch-card.recommended {
  border-color: var(--accent-border);
  background: var(--accent-soft);
}
.arch-card p {
  margin: 0;
  font-size: 13px;
  color: var(--text-secondary);
  line-height: 1.55;
}
.arch-card ul {
  margin: 0;
  padding-left: 18px;
  font-size: 12.5px;
  color: var(--muted);
  display: flex;
  flex-direction: column;
  gap: 4px;
}
.api-preview {
  margin-top: 14px;
  padding: 10px 14px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
}
.api-preview summary {
  display: flex;
  align-items: center;
  gap: 8px;
  font-size: 13px;
  font-weight: 600;
  cursor: pointer;
  user-select: none;
}
.api-list {
  margin-top: 10px;
  display: flex;
  flex-direction: column;
  gap: 6px;
  color: var(--text-secondary);
}
</style>
