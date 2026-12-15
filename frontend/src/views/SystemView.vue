<script setup lang="ts">
import { vSelectionRail } from "../appearance/selectionRail";
import { computed, onMounted, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  Activity,
  HardDrive,
  Wrench,
  Archive,
  RefreshCw,
  CheckCircle2,
  AlertTriangle,
  Database,
  Palette,
  ExternalLink,
} from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import ModalDialog from "../components/ModalDialog.vue";
import AppearanceSettings from "../components/AppearanceSettings.vue";
import GlassSettings from "../components/GlassSettings.vue";
import BackgroundSettings from "../components/BackgroundSettings.vue";
import IconSettings from "../components/IconSettings.vue";
import ReadabilitySettings from "../components/ReadabilitySettings.vue";
import ToolbarSettings from "../components/ToolbarSettings.vue";
import { apiClient } from "../api/client";
import type { BackupResult, HealthLive, HistoryOverview, MaintainResult } from "../api/types";
import {
  handleWriteError,
  healthReady,
  historyStatus,
  notify,
  refreshSystemStatus,
  snapshot,
} from "../store/appStore";
import { formatBytes, formatNumber, formatTimestampUs, metricLabel } from "../utils/format";

type SystemTab = "storage" | "appearance";

const route = useRoute();
const router = useRouter();

const parseTab = (v: unknown): SystemTab => (v === "appearance" ? "appearance" : "storage");
const activeTab = ref<SystemTab>(parseTab(route.query.tab));

watch(
  () => route.query.tab,
  (val) => {
    activeTab.value = parseTab(val);
  },
);

function setTab(tab: SystemTab) {
  activeTab.value = tab;
  void router.replace({ path: "/system", query: { tab } });
}

const healthLive = ref<HealthLive | null>(null);
const overview = ref<HistoryOverview | null>(null);
const loadingOverview = ref(false);
const overviewRangeHours = ref(24);
const overviewSensorId = ref("");

const maintainBusy = ref(false);
const lastMaintain = ref<MaintainResult | null>(null);

const backupModalOpen = ref(false);
const backupName = ref("");
const backupBusy = ref(false);
const lastBackup = ref<BackupResult | null>(null);

const capabilityItems = computed(() => {
  const c = snapshot.value?.serviceCapabilities;
  if (!c) return [];
  return [
    { label: "特征持续观察", ok: c.featureObservation },
    { label: "手动特征抓拍", ok: c.featureCapture },
    { label: "振动波形采集", ok: c.rawCapture },
    { label: "声音波形采集", ok: c.soundCapture },
    { label: "设备参数写入", ok: c.configuration },
    { label: "Replay 历史存储", ok: c.historyStorage },
    { label: "资产与监测规则", ok: Boolean(c.assetManagement) },
    { label: "AI 端侧增量训练", ok: Boolean(c.aiTraining) },
    { label: "固件在线升级", ok: c.firmwareUpdate },
  ];
});

const spaceMetrics = computed(() => {
  const sp = historyStatus.value?.space;
  if (!sp) return null;
  const total = sp.databaseBytes + sp.walBytes + sp.freeBytes;
  const used = sp.databaseBytes + sp.walBytes;
  const usedPct = total > 0 ? Math.min(100, (used / total) * 100) : 0;
  return { ...sp, used, total, usedPct };
});

async function loadOverview() {
  if (!historyStatus.value?.enabled) return;
  loadingOverview.value = true;
  try {
    const endUs = Date.now() * 1000;
    const startUs = Math.max(0, endUs - overviewRangeHours.value * 3600 * 1_000_000);
    overview.value = await apiClient.historyOverview({
      startUs,
      endUs,
      sensorId: overviewSensorId.value || undefined,
    });
  } catch {
    // ignore if empty
  } finally {
    loadingOverview.value = false;
  }
}

async function loadSystemDetails() {
  await refreshSystemStatus(true);
  try {
    healthLive.value = await apiClient.healthLive();
  } catch {
    // ignore
  }
  await loadOverview();
}

async function runMaintenance() {
  maintainBusy.value = true;
  try {
    lastMaintain.value = await apiClient.maintainHistory();
    notify(lastMaintain.value.cleanupMessage || "存储维护与 WAL 检查点执行完成", "ok");
    await refreshSystemStatus(false);
  } catch (err) {
    handleWriteError(err, "执行存储维护失败");
  } finally {
    maintainBusy.value = false;
  }
}

function openBackupModal() {
  const stamp = new Date().toISOString().replace(/[:.]/g, "-").slice(0, 19);
  backupName.value = `backup-${stamp}`;
  lastBackup.value = null;
  backupModalOpen.value = true;
}

async function submitBackup() {
  if (!backupName.value.trim()) {
    notify("请输入备份目录名", "warn");
    return;
  }
  backupBusy.value = true;
  try {
    lastBackup.value = await apiClient.createHistoryBackup(backupName.value.trim());
    notify(`在线备份完成并校验通过（${formatBytes(lastBackup.value.bytes)}）`, "ok");
  } catch (err) {
    handleWriteError(err, "创建在线备份失败");
  } finally {
    backupBusy.value = false;
  }
}

onMounted(() => {
  void loadSystemDetails();
});
</script>

<template>
  <div class="stack">
    <!-- Clean 2-tab separation: Operations default vs Appearance tucked neatly away -->
    <nav v-selection-rail="{ value: activeTab, selector: '.tab-btn.active' }" class="tabs" role="tablist" aria-label="系统与设置分区">
      <button
        type="button"
        role="tab"
        class="tab-btn"
        :class="{ active: activeTab === 'storage' }"
        :aria-selected="activeTab === 'storage'"
        @click="setTab('storage')"
      >
        <HardDrive :size="15" />
        存储与运维
      </button>
      <button
        type="button"
        role="tab"
        class="tab-btn"
        :class="{ active: activeTab === 'appearance' }"
        :aria-selected="activeTab === 'appearance'"
        @click="setTab('appearance')"
      >
        <Palette :size="15" />
        外观与个性化
      </button>
    </nav>

    <!-- TAB 1: Storage & System Operations -->
    <template v-if="activeTab === 'storage'">
      <section class="card">
        <div class="card-header">
          <div>
            <h2>
              <Activity :size="17" />
              服务健康与能力矩阵
            </h2>
            <p class="card-subtitle">
              实时读取 <code>/api/v1/health/live</code> 与 <code>/api/v1/health/ready</code>（支持 503 降级状态完整解析）
            </p>
          </div>
          <button type="button" class="btn btn-secondary btn-sm" @click="loadSystemDetails">
            <RefreshCw :size="14" />
            立即探测
          </button>
        </div>

        <div class="kpi-grid" style="margin-bottom: 16px">
          <div class="kpi-card">
            <span class="kpi-label">存活探针 (/health/live)</span>
            <span class="kpi-value" style="font-size: 1.05rem">
              <StatusBadge :tone="healthLive?.status === 'alive' ? 'ok' : 'neutral'" dot>
                {{ healthLive?.status === "alive" ? "服务存活 (alive)" : "等待探测" }}
              </StatusBadge>
            </span>
            <span class="kpi-foot">{{ healthLive?.readOnly ? "只读模式" : "可写控制模式" }}</span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">就绪探针 (/health/ready)</span>
            <span class="kpi-value" style="font-size: 1.05rem">
              <StatusBadge
                :tone="healthReady?.status === 'ready' ? 'ok' : healthReady ? 'warn' : 'neutral'"
                dot
              >
                {{ healthReady ? `${healthReady.status} (HTTP ${healthReady.httpStatus})` : "未知" }}
              </StatusBadge>
            </span>
            <span class="kpi-foot">
              就绪 {{ healthReady?.readySensors ?? 0 }} / 采集中 {{ healthReady?.acquiringSensors ?? 0 }} /
              配置 {{ healthReady?.configuredSensors ?? 0 }}
            </span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">Replay 存储引擎</span>
            <span class="kpi-value" style="font-size: 1.05rem">
              <StatusBadge :tone="historyStatus?.enabled ? 'ok' : 'neutral'" dot>
                {{ historyStatus?.enabled ? "运行正常" : "未启用" }}
              </StatusBadge>
            </span>
            <span class="kpi-foot mono truncate" :title="historyStatus?.directory">
              {{ historyStatus?.directory || "—" }}
            </span>
          </div>
        </div>

        <div class="cap-grid">
          <div v-for="cap in capabilityItems" :key="cap.label" class="cap-item">
            <CheckCircle2 v-if="cap.ok" :size="15" class="text-ok" />
            <AlertTriangle v-else :size="15" class="muted" />
            <span>{{ cap.label }}</span>
            <StatusBadge :tone="cap.ok ? 'ok' : 'neutral'" style="margin-left: auto">
              {{ cap.ok ? "已启用" : "关闭" }}
            </StatusBadge>
          </div>
        </div>
      </section>

      <section v-if="historyStatus?.enabled" class="card">
        <div class="card-header">
          <div>
            <h2>
              <HardDrive :size="17" />
              Replay 历史存储空间、入库账本与维护
            </h2>
            <p class="card-subtitle">
              工作目录 <code class="mono">{{ historyStatus.directory }}</code> · 导出目录
              <code class="mono">{{ historyStatus.exportDirectory || "未配置" }}</code> · 保留策略
              {{ historyStatus.retentionSeconds ? `${Math.round(historyStatus.retentionSeconds / 86400)} 天` : "不限期" }}
            </p>
          </div>
          <div class="row">
            <button
              type="button"
              class="btn btn-secondary btn-sm"
              :disabled="maintainBusy"
              @click="runMaintenance"
            >
              <Wrench :size="14" />
              {{ maintainBusy ? "维护中…" : "立即执行存储维护" }}
            </button>
            <button
              type="button"
              class="btn btn-primary btn-sm"
              :disabled="!historyStatus.backupSupported || !historyStatus.exportDirectory"
              @click="openBackupModal"
            >
              <Archive :size="14" />
              创建在线备份
            </button>
          </div>
        </div>

        <div v-if="spaceMetrics" class="storage-bar-box">
          <div class="row-between small">
            <span>
              数据库占用 <strong>{{ formatBytes(spaceMetrics.databaseBytes) }}</strong> + WAL
              <strong>{{ formatBytes(spaceMetrics.walBytes) }}</strong>（可复用页
              {{ formatBytes(spaceMetrics.reusableBytes) }}）
            </span>
            <span class="mono">磁盘剩余 {{ formatBytes(spaceMetrics.freeBytes) }}</span>
          </div>
          <div class="storage-track">
            <div class="storage-fill" :style="{ width: `${Math.max(1.5, spaceMetrics.usedPct)}%` }" />
          </div>
        </div>

        <dl class="kv-grid" style="margin-top: 14px">
          <div>
            <dt>累计入库记录数</dt>
            <dd class="mono">{{ historyStatus.ledger.insertedRecords.toLocaleString() }}</dd>
          </div>
          <div>
            <dt>已提交 / 队列批次</dt>
            <dd class="mono">
              {{ historyStatus.ledger.committedBatches.toLocaleString() }} /
              {{ historyStatus.ledger.queuedBatches }}
            </dd>
          </div>
          <div>
            <dt>异常批次 (丢弃 / 失败)</dt>
            <dd
              class="mono"
              :class="
                historyStatus.ledger.droppedBatches + historyStatus.ledger.failedBatches > 0
                  ? 'text-danger'
                  : 'text-ok'
              "
            >
              {{ historyStatus.ledger.droppedBatches }} / {{ historyStatus.ledger.failedBatches }}
            </dd>
          </div>
          <div>
            <dt>已执行维护次数</dt>
            <dd class="mono">{{ historyStatus.ledger.maintenanceRuns }}</dd>
          </div>
          <div>
            <dt>最早记录时间</dt>
            <dd class="mono small">{{ formatTimestampUs(historyStatus.batchState.recordTimeFromUs) }}</dd>
          </div>
          <div>
            <dt>已存储去重回执</dt>
            <dd class="mono">{{ historyStatus.batchState.storedReceipts.toLocaleString() }}</dd>
          </div>
        </dl>

        <div v-if="historyStatus.ledger.lastError" class="banner banner-danger" style="margin-top: 12px">
          <AlertTriangle :size="15" />
          <span>最近入库错误：{{ historyStatus.ledger.lastError.message }}</span>
        </div>

        <div v-if="lastMaintain" class="banner banner-ok" style="margin-top: 12px">
          <CheckCircle2 :size="15" />
          <span>
            维护完成：{{ lastMaintain.cleanupMessage }}（清理记录 {{ lastMaintain.recordsDeleted }} ·
            事件 {{ lastMaintain.eventsDeleted }} · 回执 {{ lastMaintain.receiptsDeleted }}）
          </span>
        </div>
      </section>

      <section v-if="historyStatus?.enabled" class="card">
        <div class="card-header">
          <div>
            <h3>
              <Database :size="16" />
              全库数据覆盖概览
            </h3>
            <p class="card-subtitle">
              <template v-if="overview">
                总覆盖率 {{ overview.coverage !== null ? `${(overview.coverage * 100).toFixed(1)}%` : "—" }} ·
                异常事件 {{ overview.anomalyCount }} 次 · 共 {{ overview.series.length }} 条数据系列
              </template>
              <template v-else>通过 <code>/api/v1/history/overview</code> 汇总全部传感器历史连续性</template>
            </p>
          </div>
          <div class="row">
            <select v-model="overviewSensorId" style="width: auto" @change="loadOverview">
              <option value="">全部传感器</option>
              <option v-for="s in snapshot?.sensors ?? []" :key="s.id" :value="s.id">
                {{ s.name }}
              </option>
            </select>
            <select v-model.number="overviewRangeHours" style="width: auto" @change="loadOverview">
              <option :value="1">近 1 小时</option>
              <option :value="6">近 6 小时</option>
              <option :value="24">近 24 小时</option>
              <option :value="168">近 7 天</option>
            </select>
          </div>
        </div>

        <div v-if="loadingOverview && !overview" class="empty-state">正在统计覆盖率…</div>
        <div v-else-if="!overview?.series.length" class="empty-state">所选时间窗内暂无历史归档系列。</div>
        <div v-else class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>传感器</th>
                <th>指标系列</th>
                <th>单位</th>
                <th>覆盖率</th>
                <th>异常次数</th>
                <th>回放</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="s in overview.series.slice(0, 30)" :key="`${s.sensorId}-${s.dataType}-${s.unit}`">
                <td class="mono">{{ s.sensorId }}</td>
                <td>{{ metricLabel(s.dataType) }}</td>
                <td class="mono">{{ s.unit || "—" }}</td>
                <td class="mono">{{ s.coverage !== null ? `${formatNumber(s.coverage * 100, 1)}%` : "—" }}</td>
                <td class="mono">{{ s.anomalyCount }}</td>
                <td>
                  <button
                    type="button"
                    class="btn btn-ghost btn-sm"
                    @click="
                      router.push({
                        name: 'sensor-workbench',
                        params: { id: s.sensorId },
                        query: { tab: 'history', dataType: s.dataType },
                      })
                    "
                  >
                    <ExternalLink :size="13" />
                    查看
                  </button>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
      </section>
    </template>

    <!-- TAB 2: Full Apple Liquid Glass Personalization Suite (tucked away from daily ops) -->
    <div v-else class="settings-panels">
      <AppearanceSettings />
      <GlassSettings />
      <BackgroundSettings />
      <IconSettings />
      <ReadabilitySettings />
      <ToolbarSettings />
    </div>

    <!-- Online Backup Modal -->
    <ModalDialog
      :open="backupModalOpen"
      title="创建 Replay 在线校验备份"
      subtitle="使用 SQLite 在线备份 API 生成一致快照并计算 SHA-256 校验值"
      @close="backupModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>备份目录名（输出至 {{ historyStatus?.exportDirectory }}）</label>
          <input v-model="backupName" type="text" class="mono" />
        </div>
        <div v-if="lastBackup" class="banner banner-ok">
          <div>
            <strong>备份完成并校验通过 ({{ lastBackup.elapsedMs }} ms)</strong>
            <div class="mono small" style="margin-top: 6px; word-break: break-all">
              路径：{{ lastBackup.directory }}<br />
              大小：{{ formatBytes(lastBackup.bytes) }} · 记录 {{ lastBackup.records.toLocaleString() }} 条<br />
              SHA-256：{{ lastBackup.sha256 }}
            </div>
          </div>
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="backupModalOpen = false">关闭</button>
        <button type="button" class="btn btn-primary" :disabled="backupBusy" @click="submitBackup">
          <Archive :size="14" />
          {{ backupBusy ? "正在备份并校验…" : "开始在线备份" }}
        </button>
      </template>
    </ModalDialog>
  </div>
</template>

<style scoped>
.cap-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(220px, 1fr));
  gap: 8px;
}
.cap-item {
  display: flex;
  align-items: center;
  gap: 8px;
  padding: 9px 12px;
  border-radius: var(--radius-sm);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  font-size: 13px;
}
.storage-bar-box {
  padding: 12px 14px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  display: flex;
  flex-direction: column;
  gap: 8px;
}
.storage-track {
  height: 10px;
  border-radius: 999px;
  background: var(--border);
  overflow: hidden;
}
.storage-fill {
  height: 100%;
  background: linear-gradient(90deg, var(--accent), var(--info));
  border-radius: 999px;
}
</style>
