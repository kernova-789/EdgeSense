<script setup lang="ts">
import { computed } from "vue";
import { useRouter } from "vue-router";
import {
  Activity,
  Cpu,
  Bell,
  HardDrive,
  ArrowRight,
  SlidersHorizontal,
  History,
  Waves,
  CheckCircle2,
  AlertTriangle,
} from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import {
  activeAlarmsCount,
  healthReady,
  historyStatus,
  loadingSnapshot,
  onlineSensorsCount,
  snapshot,
} from "../store/appStore";
import {
  CONNECTION_LABELS,
  MODE_LABELS,
  ROUTE_LABELS,
  formatBytes,
  formatNumber,
  formatRelativeAge,
  formatTime,
  zoneTone,
} from "../utils/format";

const router = useRouter();

const sensors = computed(() => snapshot.value?.sensors ?? []);
const alarms = computed(() => snapshot.value?.alarms.slice(0, 6) ?? []);
const recentOps = computed(() => snapshot.value?.operations.slice(0, 6) ?? []);

const machinesById = computed(() =>
  new Map((snapshot.value?.machines ?? []).map((m) => [m.id, m])),
);

const storageUsedBytes = computed(() => {
  const sp = historyStatus.value?.space;
  return sp ? sp.databaseBytes + sp.walBytes : null;
});

function worstZone(zones: Array<{ zone: string }>): string | null {
  const order = ["D", "C", "B", "A", "?"];
  for (const z of order) {
    if (zones.some((item) => item.zone === z)) return z;
  }
  return null;
}

function openSensor(id: string, tab = "signals") {
  void router.push({ name: "sensor-workbench", params: { id }, query: { tab } });
}
</script>

<template>
  <div class="overview-page">
    <!-- Top KPI Strip -->
    <section class="kpi-grid" aria-label="系统关键指标">
      <div class="kpi-card">
        <span class="kpi-label">
          <span>传感器在线 / 配置</span>
          <Cpu :size="15" />
        </span>
        <span class="kpi-value mono">
          {{ onlineSensorsCount }} <small>/ {{ sensors.length }}</small>
        </span>
        <span class="kpi-foot">
          就绪 {{ healthReady?.readySensors ?? onlineSensorsCount }} · 采集中
          {{ healthReady?.acquiringSensors ?? onlineSensorsCount }}
        </span>
      </div>

      <div class="kpi-card">
        <span class="kpi-label">
          <span>活动未确认告警</span>
          <Bell :size="15" />
        </span>
        <span class="kpi-value mono" :class="activeAlarmsCount > 0 ? 'text-danger' : 'text-ok'">
          {{ activeAlarmsCount }}
        </span>
        <span class="kpi-foot">
          告警历史共 {{ snapshot?.alarms.length ?? 0 }} 条 ·
          <a href="" @click.prevent="router.push('/events')">查看全部</a>
        </span>
      </div>

      <div class="kpi-card">
        <span class="kpi-label">
          <span>Replay 历史库</span>
          <HardDrive :size="15" />
        </span>
        <span class="kpi-value mono">
          {{ storageUsedBytes !== null ? formatBytes(storageUsedBytes) : "未启用" }}
        </span>
        <span class="kpi-foot">
          <template v-if="historyStatus">
            已入库 {{ historyStatus.ledger.insertedRecords.toLocaleString() }} 条 · 磁盘可用
            {{ formatBytes(historyStatus.space.freeBytes) }}
          </template>
          <template v-else>纯实时采集模式</template>
        </span>
      </div>

      <div class="kpi-card">
        <span class="kpi-label">
          <span>服务模式与能力</span>
          <Activity :size="15" />
        </span>
        <span class="kpi-value" style="font-size: 1.05rem; margin-top: 2px">
          <StatusBadge
            :tone="snapshot?.serviceCapabilities.readOnly ? 'warn' : 'ok'"
            dot
          >
            {{ snapshot?.serviceCapabilities.readOnly ? "只读观察模式" : "完整采控模式" }}
          </StatusBadge>
        </span>
        <span class="kpi-foot">
          资产 {{ snapshot?.machines.length ?? 0 }} 台 · 快照 {{ formatTime(snapshot?.updatedAt) }}
        </span>
      </div>
    </section>

    <!-- Live Sensor Cards -->
    <section class="card">
      <div class="card-header">
        <div>
          <h2>传感器实时监测矩阵</h2>
          <p class="card-subtitle">
            覆盖全部已配置的 RS485 通道（包括在线采集节点与未接入端口），点击即可进入实时示波与配置工作台
          </p>
        </div>
        <button type="button" class="btn btn-secondary btn-sm" @click="router.push('/sensors')">
          全部通道清单
          <ArrowRight :size="14" />
        </button>
      </div>

      <div v-if="loadingSnapshot && sensors.length === 0" class="empty-state">
        正在从 EdgeSense 服务同步传感器列表…
      </div>
      <div v-else-if="sensors.length === 0" class="empty-state">
        当前服务配置中暂无传感器定义。
      </div>
      <div v-else class="sensor-cards-grid">
        <article
          v-for="sensor in sensors"
          :key="sensor.id"
          class="sensor-card"
          :class="{ offline: !sensor.online }"
        >
          <div class="sensor-card-top">
            <div class="min-w-0">
              <div class="row" style="gap: 8px">
                <strong class="sensor-name">{{ sensor.name }}</strong>
                <StatusBadge :tone="sensor.online ? 'ok' : 'neutral'" dot :pulse="sensor.online">
                  {{ sensor.online ? "在线" : "离线" }}
                </StatusBadge>
              </div>
              <div class="sensor-meta mono">
                {{ sensor.port }} · {{ sensor.model.toUpperCase() }} ·
                {{
                  sensor.machineId
                    ? `${machinesById.get(sensor.machineId)?.name || sensor.machineId} / ${sensor.point || "未设测点"}`
                    : "尚未绑定机器测点"
                }}
              </div>
            </div>
            <StatusBadge
              v-if="worstZone(sensor.vibrationEvaluations)"
              :tone="zoneTone(worstZone(sensor.vibrationEvaluations)!)"
            >
              {{
                worstZone(sensor.vibrationEvaluations) === "?"
                  ? "烈度待条件"
                  : `烈度 ${worstZone(sensor.vibrationEvaluations)} 区`
              }}
            </StatusBadge>
          </div>

          <!-- Key 4 real-time measurements -->
          <div class="metrics-strip">
            <div class="metric-cell">
              <span>温度</span>
              <strong class="mono">{{ formatNumber(sensor.temperatureC, 1) }} <small>°C</small></strong>
            </div>
            <div class="metric-cell">
              <span>速度 RMS (最大轴)</span>
              <strong class="mono">{{ formatNumber(sensor.velocityRmsMax, 2) }} <small>mm/s</small></strong>
            </div>
            <div class="metric-cell">
              <span>加速度 RMS</span>
              <strong class="mono">{{ formatNumber(sensor.accelRmsMax, 2) }} <small>m/s²</small></strong>
            </div>
            <div class="metric-cell">
              <span>声音 RMS</span>
              <strong class="mono">
                <template v-if="sensor.model !== 'xyzs'">—</template>
                <template v-else-if="sensor.soundRmsDb !== null">
                  {{ formatNumber(sensor.soundRmsDb, 1) }} <small>dB</small>
                </template>
                <template v-else-if="sensor.online && sensor.featureFresh">
                  <small style="font-size: 12px; color: var(--muted)">原始待标定</small>
                </template>
                <template v-else>— <small>dB</small></template>
              </strong>
            </div>
          </div>

          <!-- Acquisition state machine summary -->
          <div class="acq-strip">
            <span v-if="sensor.acquisition" class="acq-item">
              模式：<strong>{{ MODE_LABELS[sensor.acquisition.appliedMode] || sensor.acquisition.appliedMode }}</strong>
            </span>
            <span v-if="sensor.acquisition" class="acq-item">
              路线：<strong>{{ ROUTE_LABELS[sensor.acquisition.route] || sensor.acquisition.route }}</strong>
            </span>
            <span v-if="sensor.acquisition" class="acq-item">
              链路：{{ CONNECTION_LABELS[sensor.acquisition.connection] || sensor.acquisition.connection }}
            </span>
            <span class="acq-item">
              样本：{{ formatRelativeAge(sensor.featureAgeMs) }}
            </span>
          </div>

          <div v-if="sensor.error" class="sensor-err">
            <AlertTriangle :size="13" />
            <span>{{ sensor.error.message }}</span>
          </div>

          <div class="sensor-actions">
            <button type="button" class="btn btn-primary btn-sm" @click="openSensor(sensor.id, 'signals')">
              <Waves :size="14" />
              进入工作台
            </button>
            <button type="button" class="btn btn-secondary btn-sm" @click="openSensor(sensor.id, 'history')">
              <History :size="14" />
              历史回放
            </button>
            <button type="button" class="btn btn-secondary btn-sm" @click="openSensor(sensor.id, 'config')">
              <SlidersHorizontal :size="14" />
              设备配置
            </button>
          </div>
        </article>
      </div>
    </section>

    <!-- Bottom 2-column: Active Alarms & Recent Audit Operations -->
    <section class="grid grid-2">
      <div class="card">
        <div class="card-header">
          <div>
            <h3>最新监测告警</h3>
            <p class="card-subtitle">来自监测引擎实时规则与振动国标评估</p>
          </div>
          <button type="button" class="btn btn-ghost btn-sm" @click="router.push('/events')">
            全部告警
            <ArrowRight :size="14" />
          </button>
        </div>

        <div v-if="alarms.length === 0" class="empty-state">
          <CheckCircle2 :size="24" style="color: var(--ok); margin-bottom: 6px" />
          <div>当前无监测告警记录，设备运行平稳。</div>
        </div>
        <div v-else class="feed-list">
          <div v-for="alarm in alarms" :key="alarm.id" class="feed-item">
            <div class="row-between">
              <div class="row" style="gap: 6px">
                <StatusBadge
                  :tone="alarm.condition === 'recovered' ? 'ok' : alarm.severity === 'critical' ? 'danger' : 'warn'"
                  dot
                >
                  {{ alarm.condition === "recovered" ? "已恢复" : alarm.severity === "critical" ? "严重" : "预警" }}
                </StatusBadge>
                <strong>{{ alarm.title }}</strong>
                <span class="mono small muted">{{ alarm.sensorId }}</span>
              </div>
              <span class="mono small muted">{{ formatTime(alarm.at) }}</span>
            </div>
            <p class="feed-detail">{{ alarm.detail }}</p>
            <div class="row-between small muted">
              <span>{{ alarm.acknowledged ? `已由 ${alarm.confirmedBy || "操作员"} 确认` : "待人工确认" }}</span>
              <button
                type="button"
                class="btn btn-ghost btn-sm"
                @click="
                  router.push({
                    name: 'sensor-workbench',
                    params: { id: alarm.sensorId },
                    query: {
                      tab: 'history',
                      ...(alarm.dataType ? { dataType: alarm.dataType } : {}),
                      ...(alarm.startUs ? { startUs: String(alarm.startUs) } : {}),
                      ...(alarm.endUs ? { endUs: String(alarm.endUs) } : {}),
                    },
                  })
                "
              >
                定位历史证据
              </button>
            </div>
          </div>
        </div>
      </div>

      <div class="card">
        <div class="card-header">
          <div>
            <h3>近期设备与运维操作</h3>
            <p class="card-subtitle">配置下发、手动抓拍与资产台账变更审计流</p>
          </div>
          <button
            type="button"
            class="btn btn-ghost btn-sm"
            @click="router.push({ path: '/events', query: { tab: 'audit' } })"
          >
            完整审计
            <ArrowRight :size="14" />
          </button>
        </div>

        <div v-if="recentOps.length === 0" class="empty-state">
          暂无操作审计记录。
        </div>
        <div v-else class="feed-list">
          <div v-for="op in recentOps" :key="op.id" class="feed-item">
            <div class="row-between">
              <span class="feed-msg">{{ op.message }}</span>
              <StatusBadge
                v-if="op.state"
                :tone="op.state === 'succeeded' ? 'ok' : op.state === 'failed' ? 'danger' : 'info'"
              >
                {{ op.state === "succeeded" ? "成功" : op.state === "failed" ? "失败" : "执行中" }}
              </StatusBadge>
            </div>
            <div class="row-between small muted mono">
              <span>{{ op.sensorId || "系统" }} · {{ op.actor || "system" }}</span>
              <span>{{ formatTime(op.at, true) }}</span>
            </div>
          </div>
        </div>
      </div>
    </section>
  </div>
</template>

<style scoped>
.overview-page {
  display: flex;
  flex-direction: column;
  gap: 18px;
}
.sensor-cards-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(420px, 1fr));
  gap: 14px;
}
@media (max-width: 520px) {
  .sensor-cards-grid {
    grid-template-columns: 1fr;
  }
}
.sensor-card {
  border: 1px solid var(--border);
  border-radius: var(--radius-md);
  background: var(--bg-subtle);
  padding: 15px 16px;
  display: flex;
  flex-direction: column;
  gap: 12px;
}
.sensor-card.offline {
  opacity: 0.85;
  border-style: dashed;
}
.sensor-card-top {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 10px;
}
.sensor-name {
  font-size: 15px;
  color: var(--text);
}
.sensor-meta {
  font-size: 12px;
  color: var(--muted);
  margin-top: 3px;
}
.metrics-strip {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 8px;
}
@media (max-width: 600px) {
  .metrics-strip {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
}
.metric-cell {
  background: var(--bg-surface);
  border: 1px solid var(--border);
  border-radius: var(--radius-sm);
  padding: 8px 10px;
  display: flex;
  flex-direction: column;
  gap: 2px;
}
.metric-cell span {
  font-size: 11px;
  color: var(--muted);
}
.metric-cell strong {
  font-size: 15px;
  color: var(--text);
}
.metric-cell small {
  font-size: 11px;
  font-weight: 500;
  color: var(--muted);
}
.acq-strip {
  display: flex;
  flex-wrap: wrap;
  gap: 6px 14px;
  font-size: 12px;
  color: var(--muted);
}
.acq-item strong {
  color: var(--text-secondary);
}
.sensor-err {
  display: flex;
  align-items: center;
  gap: 6px;
  font-size: 12px;
  color: var(--warn);
  background: var(--warn-soft);
  border: 1px solid var(--warn-border);
  padding: 6px 10px;
  border-radius: var(--radius-sm);
}
.sensor-actions {
  display: flex;
  flex-wrap: wrap;
  gap: 8px;
  padding-top: 2px;
}
.feed-list {
  display: flex;
  flex-direction: column;
  gap: 10px;
}
.feed-item {
  padding: 10px 12px;
  border-radius: var(--radius-sm);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  display: flex;
  flex-direction: column;
  gap: 5px;
}
.feed-detail {
  margin: 0;
  font-size: 13px;
  color: var(--text-secondary);
}
.feed-msg {
  font-size: 13px;
  font-weight: 500;
  color: var(--text);
}
</style>
