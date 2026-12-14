<script setup lang="ts">
import { computed, onMounted, reactive, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  Bell,
  BookOpenCheck,
  FileClock,
  CheckCircle2,
  Plus,
  RefreshCw,
  Download,
  History,
  Ban,
  MessageSquarePlus,
  Eye,
  Pencil,
} from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import ModalDialog from "../components/ModalDialog.vue";
import { apiClient } from "../api/client";
import type {
  HistoryRecord,
  ReplayAssessment,
  ReplayEvent,
  ReplayEventsPage,
  ReplaySeverity,
} from "../api/types";
import { applySnapshot, handleWriteError, notify, snapshot } from "../store/appStore";
import {
  ASSESSMENT_LABELS,
  SEVERITY_LABELS,
  downloadJson,
  formatNumber,
  formatTime,
  formatTimestampUs,
  metricLabel,
  parseShanghaiDateTimeInputUs,
  toShanghaiDateTimeInput,
} from "../utils/format";

type EventsTab = "alarms" | "replay" | "audit";

const route = useRoute();
const router = useRouter();

function parseTab(raw: unknown): EventsTab {
  if (raw === "replay" || raw === "audit" || raw === "alarms") return raw;
  return "alarms";
}

const activeTab = ref<EventsTab>(parseTab(route.query.tab));
watch(
  () => route.query.tab,
  (val) => {
    activeTab.value = parseTab(val);
  },
);

function setTab(tab: EventsTab) {
  activeTab.value = tab;
  void router.replace({ path: "/events", query: { tab } });
  if (tab === "replay" && !eventsPage.value) {
    void loadReplayEvents();
  }
}

// --- TAB 1: Real-time Monitor Alarms ---
const alarmFilter = ref<"all" | "active" | "unack">("all");
const ackModalOpen = ref(false);
const ackTargetId = ref("");
const ackTargetTitle = ref("");
const ackNote = ref("");
const busy = ref(false);

const filteredAlarms = computed(() => {
  const list = snapshot.value?.alarms ?? [];
  return list.filter((a) => {
    if (alarmFilter.value === "active") return a.condition === "active";
    if (alarmFilter.value === "unack") return !a.acknowledged;
    return true;
  });
});

function openAckModal(id: string, title: string, existingNote = "") {
  ackTargetId.value = id;
  ackTargetTitle.value = title;
  ackNote.value = existingNote;
  ackModalOpen.value = true;
}

async function submitAck() {
  busy.value = true;
  try {
    const next = await apiClient.acknowledgeAlarm(ackTargetId.value, ackNote.value.trim());
    applySnapshot(next);
    ackModalOpen.value = false;
    notify("告警已确认并同步归档队列", "ok");
  } catch (err) {
    handleWriteError(err, "确认告警失败");
  } finally {
    busy.value = false;
  }
}

// --- TAB 2: Replay Archived Events ---
const historyEnabled = computed(() => Boolean(snapshot.value?.serviceCapabilities.historyStorage));
const replayLifecycle = ref<"active" | "revoked" | "all">("active");
const replaySensorFilter = ref("");
const replayRangeHours = ref(24);
const eventsPage = ref<ReplayEventsPage | null>(null);
const loadingEvents = ref(false);
const loadingMoreEvents = ref(false);

const evidenceModalOpen = ref(false);
const evidenceEvent = ref<ReplayEvent | null>(null);
const evidenceRecords = ref<HistoryRecord[]>([]);
const loadingEvidence = ref(false);

const createEventOpen = ref(false);
const reviseTarget = ref<ReplayEvent | null>(null);
const createEventForm = reactive({
  sensorId: "",
  dataType: "velocity_x_rms",
  startInput: toShanghaiDateTimeInput(Date.now() - 1800_000),
  endInput: toShanghaiDateTimeInput(Date.now()),
  assessment: "warning" as ReplayAssessment,
  severity: "warning" as ReplaySeverity,
  eventType: "manual.inspection",
  description: "",
  actor: "operator",
  reason: "人工复核标定事件",
});

const noteModalOpen = ref(false);
const noteTarget = ref<ReplayEvent | null>(null);
const noteText = ref("");

function makeReqId(prefix: string) {
  return `${prefix}-${Date.now()}-${Math.random().toString(16).slice(2, 8)}`;
}

async function loadReplayEvents(append = false) {
  if (!historyEnabled.value) return;
  if (append) {
    if (!eventsPage.value?.nextCursor || loadingMoreEvents.value) return;
    loadingMoreEvents.value = true;
  } else {
    loadingEvents.value = true;
  }
  try {
    const endUs = Date.now() * 1000 + 60_000_000;
    const startUs = Math.max(0, endUs - replayRangeHours.value * 3600 * 1_000_000);
    const page = await apiClient.historyEvents({
      startUs,
      endUs,
      sensorId: replaySensorFilter.value || undefined,
      lifecycle: replayLifecycle.value,
      limit: 100,
      cursor: append ? eventsPage.value?.nextCursor ?? null : null,
    });
    if (append && eventsPage.value) {
      eventsPage.value = {
        ...page,
        items: [...eventsPage.value.items, ...page.items],
      };
    } else {
      eventsPage.value = page;
    }
  } catch (err) {
    notify(err instanceof Error ? err.message : "加载 Replay 事件失败", "danger");
  } finally {
    loadingEvents.value = false;
    loadingMoreEvents.value = false;
  }
}

function openCreateEvent() {
  reviseTarget.value = null;
  createEventForm.sensorId = snapshot.value?.sensors[0]?.id ?? "";
  createEventForm.dataType = "velocity_x_rms";
  createEventForm.startInput = toShanghaiDateTimeInput(Date.now() - 1800_000);
  createEventForm.endInput = toShanghaiDateTimeInput(Date.now());
  createEventForm.assessment = "warning";
  createEventForm.severity = "warning";
  createEventForm.eventType = "manual.inspection";
  createEventForm.description = "";
  createEventForm.reason = "人工复核标定事件";
  createEventOpen.value = true;
}

function openReviseEvent(ev: ReplayEvent) {
  reviseTarget.value = ev;
  createEventForm.sensorId = ev.sensorId;
  createEventForm.dataType = ev.dataType || "";
  createEventForm.startInput = toShanghaiDateTimeInput(Math.floor(ev.startUs / 1000));
  createEventForm.endInput = toShanghaiDateTimeInput(Math.ceil(ev.endUs / 1000));
  createEventForm.assessment = ev.assessment;
  createEventForm.severity = ev.severity;
  createEventForm.eventType = ev.eventType;
  createEventForm.description = ev.description || "";
  createEventForm.reason = "修订事件评估结论或区间";
  createEventOpen.value = true;
}

async function submitCreateEvent() {
  const startUs = parseShanghaiDateTimeInputUs(createEventForm.startInput);
  const endUs = parseShanghaiDateTimeInputUs(createEventForm.endInput);
  if (!createEventForm.sensorId || !Number.isFinite(startUs) || !Number.isFinite(endUs) || endUs <= startUs) {
    notify("请填写有效的传感器及起止时间", "warn");
    return;
  }
  busy.value = true;
  try {
    if (reviseTarget.value) {
      await apiClient.reviseHistoryEvent(reviseTarget.value.id, {
        expectedRevision: reviseTarget.value.revision,
        sensorId: createEventForm.sensorId,
        dataType: createEventForm.dataType.trim(),
        startUs,
        endUs,
        assessment: createEventForm.assessment,
        severity: createEventForm.severity,
        eventType: createEventForm.eventType.trim() || "manual.note",
        description: createEventForm.description.trim(),
        source: reviseTarget.value.source || "edgesense.ui",
        requestId: makeReqId("rev"),
        actor: createEventForm.actor.trim() || "operator",
        reason: createEventForm.reason.trim() || "人工修订",
      });
      notify(`已生成事件 ${reviseTarget.value.id} 的新修订版本`, "ok");
    } else {
      await apiClient.createHistoryEvent({
        id: makeReqId("ev"),
        sensorId: createEventForm.sensorId,
        dataType: createEventForm.dataType.trim(),
        startUs,
        endUs,
        assessment: createEventForm.assessment,
        severity: createEventForm.severity,
        eventType: createEventForm.eventType.trim() || "manual.note",
        description: createEventForm.description.trim(),
        source: "edgesense.ui",
        requestId: makeReqId("req"),
        actor: createEventForm.actor.trim() || "operator",
        reason: createEventForm.reason.trim() || "人工登记",
      });
      notify("Replay 归档事件已创建", "ok");
    }
    createEventOpen.value = false;
    reviseTarget.value = null;
    await loadReplayEvents(false);
  } catch (err) {
    handleWriteError(err, reviseTarget.value ? "修订 Replay 事件失败" : "创建 Replay 事件失败");
  } finally {
    busy.value = false;
  }
}

async function confirmReplayEvent(ev: ReplayEvent, confirmed: boolean) {
  busy.value = true;
  try {
    await apiClient.confirmHistoryEvent(ev.id, {
      expectedRevision: ev.revision,
      requestId: makeReqId("confirm"),
      actor: "operator",
      reason: confirmed ? "人工复核确认" : "取消确认",
      confirmed,
      note: ev.note || undefined,
    });
    notify(confirmed ? "事件已确认" : "已取消确认状态", "ok");
    await loadReplayEvents();
  } catch (err) {
    handleWriteError(err, "更新事件确认状态失败");
  } finally {
    busy.value = false;
  }
}

function openEventNote(ev: ReplayEvent) {
  noteTarget.value = ev;
  noteText.value = ev.note || "";
  noteModalOpen.value = true;
}

async function submitEventNote() {
  if (!noteTarget.value || !noteText.value.trim()) {
    notify("请输入非空备注内容", "warn");
    return;
  }
  busy.value = true;
  try {
    await apiClient.noteHistoryEvent(noteTarget.value.id, {
      expectedRevision: noteTarget.value.revision,
      requestId: makeReqId("note"),
      actor: "operator",
      reason: "补充人工备注",
      note: noteText.value.trim(),
    });
    noteModalOpen.value = false;
    notify("事件备注已更新", "ok");
    await loadReplayEvents();
  } catch (err) {
    handleWriteError(err, "写入事件备注失败");
  } finally {
    busy.value = false;
  }
}

async function revokeReplayEvent(ev: ReplayEvent) {
  busy.value = true;
  try {
    await apiClient.revokeHistoryEvent(ev.id, {
      expectedRevision: ev.revision,
      requestId: makeReqId("revoke"),
      actor: "operator",
      reason: "误报或已人工撤销",
    });
    notify("事件已撤销（历史审计版本保留）", "info");
    await loadReplayEvents();
  } catch (err) {
    handleWriteError(err, "撤销事件失败");
  } finally {
    busy.value = false;
  }
}

async function openEvidence(ev: ReplayEvent) {
  evidenceEvent.value = ev;
  evidenceRecords.value = [];
  evidenceModalOpen.value = true;
  loadingEvidence.value = true;
  try {
    const page = await apiClient.historyEventEvidence(ev.id, 80);
    evidenceRecords.value = page.items;
  } catch (err) {
    notify(err instanceof Error ? err.message : "加载事件证据记录失败", "danger");
  } finally {
    loadingEvidence.value = false;
  }
}

// --- TAB 3: Audit Operations ---
const auditSearch = ref("");
const filteredOps = computed(() => {
  const list = snapshot.value?.operations ?? [];
  const q = auditSearch.value.trim().toLowerCase();
  if (!q) return list;
  return list.filter(
    (op) =>
      op.message.toLowerCase().includes(q) ||
      (op.sensorId?.toLowerCase().includes(q) ?? false) ||
      (op.actor?.toLowerCase().includes(q) ?? false),
  );
});

onMounted(() => {
  if (activeTab.value === "replay") void loadReplayEvents();
});
</script>

<template>
  <div class="stack">
    <nav class="tabs" role="tablist" aria-label="告警与事件分区">
      <button
        type="button"
        class="tab-btn"
        :class="{ active: activeTab === 'alarms' }"
        @click="setTab('alarms')"
      >
        <Bell :size="15" />
        实时监测告警 ({{ snapshot?.alarms.length ?? 0 }})
      </button>
      <button
        type="button"
        class="tab-btn"
        :class="{ active: activeTab === 'replay' }"
        @click="setTab('replay')"
      >
        <BookOpenCheck :size="15" />
        Replay 归档事件库
      </button>
      <button
        type="button"
        class="tab-btn"
        :class="{ active: activeTab === 'audit' }"
        @click="setTab('audit')"
      >
        <FileClock :size="15" />
        设备操作审计 ({{ snapshot?.operations.length ?? 0 }})
      </button>
    </nav>

    <!-- TAB 1: Real-time Monitor Alarms -->
    <section v-if="activeTab === 'alarms'" class="stack">
      <div class="card card-compact">
        <div class="row-between">
          <div class="row">
            <button
              v-for="f in [
                { k: 'all', l: '全部告警' },
                { k: 'active', l: '仅活动告警' },
                { k: 'unack', l: '仅待确认' },
              ] as const"
              :key="f.k"
              type="button"
              class="btn btn-sm"
              :class="alarmFilter === f.k ? 'btn-primary' : 'btn-secondary'"
              @click="alarmFilter = f.k"
            >
              {{ f.l }}
            </button>
          </div>
          <span class="small muted">确认告警将自动同步至 Replay 归档事件库</span>
        </div>
      </div>

      <div class="card" style="padding: 0; overflow: hidden">
        <div v-if="filteredAlarms.length === 0" class="empty-state">
          <CheckCircle2 :size="24" style="color: var(--ok); margin-bottom: 6px" />
          <div>当前筛选条件下无监测告警记录。</div>
        </div>
        <div v-else class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>状态 / 级别</th>
                <th>标题与详情</th>
                <th>传感器 / 指标</th>
                <th>触发与恢复时间</th>
                <th>确认状态</th>
                <th>操作</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="a in filteredAlarms" :key="a.id">
                <td>
                  <div class="stack" style="gap: 4px; align-items: flex-start">
                    <StatusBadge
                      :tone="a.condition === 'recovered' ? 'ok' : a.severity === 'critical' ? 'danger' : 'warn'"
                      dot
                    >
                      {{ a.condition === "recovered" ? "已恢复" : a.condition === "active" ? "活动中" : "待刷新" }} ·
                      {{ a.severity === "critical" ? "严重" : "预警" }}
                    </StatusBadge>
                  </div>
                </td>
                <td>
                  <strong>{{ a.title }}</strong>
                  <div class="small muted">{{ a.detail }}</div>
                  <div v-if="a.basis" class="small muted">依据：{{ a.basis }}</div>
                </td>
                <td class="mono small">
                  <div>{{ a.sensorId }}</div>
                  <div class="muted">{{ a.dataType ? metricLabel(a.dataType) : "设备状态" }}</div>
                </td>
                <td class="mono small">
                  <div>{{ formatTime(a.at, true) }}</div>
                  <div v-if="a.recoveredAt" class="muted">恢复 {{ formatTime(a.recoveredAt) }}</div>
                </td>
                <td>
                  <template v-if="a.acknowledged">
                    <StatusBadge tone="ok">已确认</StatusBadge>
                    <div class="small muted" style="margin-top: 3px">
                      {{ a.confirmedBy || "操作员" }}{{ a.note ? ` · ${a.note}` : "" }}
                    </div>
                  </template>
                  <StatusBadge v-else tone="warn">待确认</StatusBadge>
                </td>
                <td>
                  <div class="row" style="gap: 6px">
                    <button
                      type="button"
                      class="btn btn-primary btn-sm"
                      @click="openAckModal(a.id, a.title, a.note || '')"
                    >
                      {{ a.acknowledged ? "更新备注" : "确认告警" }}
                    </button>
                    <button
                      type="button"
                      class="btn btn-secondary btn-sm"
                      @click="
                        router.push({
                          name: 'sensor-workbench',
                          params: { id: a.sensorId },
                          query: {
                            tab: 'history',
                            ...(a.dataType ? { dataType: a.dataType } : {}),
                            ...(a.startUs ? { startUs: String(a.startUs) } : {}),
                            ...(a.endUs ? { endUs: String(a.endUs) } : {}),
                          },
                        })
                      "
                    >
                      <History :size="13" />
                      查证据
                    </button>
                  </div>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </section>

    <!-- TAB 2: Replay Archived Events -->
    <section v-else-if="activeTab === 'replay'" class="stack">
      <div v-if="!historyEnabled" class="banner banner-info">
        <span>Replay 历史存储未启用，无法管理归档事件库。</span>
      </div>
      <template v-else>
        <div class="card card-compact">
          <div class="row-between">
            <div class="row">
              <select
                v-model="replaySensorFilter"
                style="width: auto"
                @change="loadReplayEvents(false)"
              >
                <option value="">全部传感器</option>
                <option v-for="s in snapshot?.sensors ?? []" :key="s.id" :value="s.id">
                  {{ s.name }} ({{ s.id }})
                </option>
              </select>
              <select
                v-model="replayLifecycle"
                style="width: auto"
                @change="loadReplayEvents(false)"
              >
                <option value="active">有效事件 (active)</option>
                <option value="revoked">已撤销事件 (revoked)</option>
                <option value="all">全部生命周期 (all)</option>
              </select>
              <select
                v-model.number="replayRangeHours"
                style="width: auto"
                @change="loadReplayEvents(false)"
              >
                <option :value="6">近 6 小时</option>
                <option :value="24">近 24 小时</option>
                <option :value="168">近 7 天</option>
                <option :value="720">近 30 天</option>
              </select>
              <button type="button" class="btn btn-secondary btn-sm" :disabled="loadingEvents" @click="loadReplayEvents(false)">
                <RefreshCw :size="14" />
                刷新
              </button>
            </div>
            <button type="button" class="btn btn-primary btn-sm" @click="openCreateEvent">
              <Plus :size="15" />
              人工登记归档事件
            </button>
          </div>
        </div>

        <div v-if="eventsPage" class="kpi-grid">
          <div class="kpi-card">
            <span class="kpi-label">总事件数</span>
            <span class="kpi-value mono">{{ eventsPage.summary.total }}</span>
            <span class="kpi-foot">有效 {{ eventsPage.summary.active }} / 已撤销 {{ eventsPage.summary.revoked }}</span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">复核确认情况</span>
            <span class="kpi-value mono">{{ eventsPage.summary.confirmed }}</span>
            <span class="kpi-foot">待确认 {{ eventsPage.summary.unconfirmed }}</span>
          </div>
          <div class="kpi-card">
            <span class="kpi-label">活动风险事件</span>
            <span class="kpi-value mono">{{ eventsPage.summary.activeRiskCount }}</span>
            <span class="kpi-foot">
              累计风险时长 {{ formatNumber(eventsPage.summary.activeRiskDurationUs / 60_000_000, 1) }} 分钟
            </span>
          </div>
        </div>

        <div class="card" style="padding: 0; overflow: hidden">
          <div v-if="loadingEvents && !eventsPage" class="empty-state">加载 Replay 事件中…</div>
          <div v-else-if="!eventsPage?.items.length" class="empty-state">
            所选时间窗口内暂无 Replay 归档事件。
          </div>
          <div v-else class="table-wrap">
            <table class="data-table">
              <thead>
                <tr>
                  <th>评估 / 级别</th>
                  <th>事件类型与描述</th>
                  <th>传感器 / 区间</th>
                  <th>修订 / 确认</th>
                  <th>操作</th>
                </tr>
              </thead>
              <tbody>
                <tr v-for="ev in eventsPage.items" :key="ev.id">
                  <td>
                    <div class="stack" style="gap: 4px; align-items: flex-start">
                      <StatusBadge
                        :tone="
                          ev.revoked
                            ? 'neutral'
                            : ev.severity === 'critical'
                              ? 'danger'
                              : ev.severity === 'warning'
                                ? 'warn'
                                : 'info'
                        "
                      >
                        {{ ev.revoked ? "已撤销" : ASSESSMENT_LABELS[ev.assessment] || ev.assessment }} ·
                        {{ SEVERITY_LABELS[ev.severity] || ev.severity }}
                      </StatusBadge>
                      <span class="mono small muted">rev {{ ev.revision }}</span>
                    </div>
                  </td>
                  <td>
                    <strong>{{ ev.eventType }}</strong>
                    <div class="small muted">{{ ev.description || "无描述" }}</div>
                    <div v-if="ev.note" class="small" style="color: var(--accent)">备注：{{ ev.note }}</div>
                  </td>
                  <td class="mono small">
                    <div>{{ ev.sensorId }} · {{ ev.dataType ? metricLabel(ev.dataType) : "全通道" }}</div>
                    <div class="muted">
                      {{ formatTimestampUs(ev.startUs) }} → {{ formatTimestampUs(ev.endUs, false) }}
                    </div>
                  </td>
                  <td>
                    <StatusBadge :tone="ev.confirmed ? 'ok' : 'neutral'">
                      {{ ev.confirmed ? `已确认 (${ev.confirmedBy || "op"})` : "未确认" }}
                    </StatusBadge>
                  </td>
                  <td>
                    <div class="row" style="gap: 6px">
                      <button type="button" class="btn btn-secondary btn-sm" @click="openEvidence(ev)">
                        <Eye :size="13" />
                        证据
                      </button>
                      <button
                        v-if="!ev.revoked"
                        type="button"
                        class="btn btn-secondary btn-sm"
                        @click="openReviseEvent(ev)"
                      >
                        <Pencil :size="13" />
                        修订
                      </button>
                      <button
                        v-if="!ev.revoked"
                        type="button"
                        class="btn btn-secondary btn-sm"
                        :disabled="busy"
                        @click="confirmReplayEvent(ev, !ev.confirmed)"
                      >
                        {{ ev.confirmed ? "撤回确认" : "确认" }}
                      </button>
                      <button
                        v-if="!ev.revoked"
                        type="button"
                        class="btn btn-secondary btn-sm"
                        @click="openEventNote(ev)"
                      >
                        <MessageSquarePlus :size="13" />
                        备注
                      </button>
                      <button
                        v-if="!ev.revoked"
                        type="button"
                        class="btn btn-danger-ghost btn-sm"
                        :disabled="busy"
                        @click="revokeReplayEvent(ev)"
                      >
                        <Ban :size="13" />
                        撤销
                      </button>
                    </div>
                  </td>
                </tr>
              </tbody>
            </table>
          </div>
          <div v-if="eventsPage?.hasMore" style="display: flex; justify-content: center; padding: 12px">
            <button
              type="button"
              class="btn btn-secondary btn-sm"
              :disabled="loadingMoreEvents"
              @click="loadReplayEvents(true)"
            >
              {{ loadingMoreEvents ? "加载中…" : "加载更多归档事件（游标分页）" }}
            </button>
          </div>
        </div>
      </template>
    </section>

    <!-- TAB 3: Audit Operations -->
    <section v-else class="stack">
      <div class="card card-compact">
        <div class="row-between">
          <input
            v-model="auditSearch"
            type="search"
            style="max-width: 340px"
            placeholder="过滤操作员、传感器 ID 或任务描述…"
          />
          <button
            type="button"
            class="btn btn-secondary btn-sm"
            @click="downloadJson(`edgesense-audit-${Date.now()}.json`, filteredOps)"
          >
            <Download :size="14" />
            导出审计 JSON
          </button>
        </div>
      </div>

      <div class="card" style="padding: 0; overflow: hidden">
        <div v-if="filteredOps.length === 0" class="empty-state">暂无匹配的审计流水。</div>
        <div v-else class="table-wrap">
          <table class="data-table">
            <thead>
              <tr>
                <th>时间</th>
                <th>操作员 / 传感器</th>
                <th>状态</th>
                <th>操作摘要与读回校验</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="op in filteredOps" :key="op.id">
                <td class="mono small">{{ formatTime(op.at, true) }}</td>
                <td class="mono small">
                  <div>{{ op.actor || "system" }}</div>
                  <div class="muted">{{ op.sensorId || "全局" }}</div>
                </td>
                <td>
                  <StatusBadge
                    :tone="
                      op.state === 'succeeded'
                        ? 'ok'
                        : op.state === 'failed'
                          ? 'danger'
                          : op.state === 'pending'
                            ? 'info'
                            : 'neutral'
                    "
                  >
                    {{ op.state || "已记录" }}
                  </StatusBadge>
                </td>
                <td>
                  <div>{{ op.message }}</div>
                  <div v-if="op.readback && Object.keys(op.readback).length" class="row" style="margin-top: 6px; gap: 6px">
                    <span
                      v-for="(val, key) in op.readback"
                      :key="key"
                      class="mono small"
                      style="padding: 2px 7px; border-radius: 4px; background: var(--ok-soft); border: 1px solid var(--ok-border)"
                    >
                      {{ key }}={{ val.value }}
                    </span>
                  </div>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </section>

    <!-- Acknowledge Alarm Modal -->
    <ModalDialog
      :open="ackModalOpen"
      title="确认监测告警"
      :subtitle="ackTargetTitle"
      @close="ackModalOpen = false"
    >
      <div class="field">
        <label>现场处置说明 / 复核备注（最多 512 字）</label>
        <textarea v-model="ackNote" rows="3" placeholder="例如：已现场核查轴承温升正常，安排下次停机紧固" />
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="ackModalOpen = false">取消</button>
        <button type="button" class="btn btn-primary" :disabled="busy" @click="submitAck">
          确认提交
        </button>
      </template>
    </ModalDialog>

    <!-- Create / Revise Replay Event Modal -->
    <ModalDialog
      :open="createEventOpen"
      :title="reviseTarget ? `修订 Replay 事件 (${reviseTarget.id} · rev ${reviseTarget.revision})` : '人工登记 Replay 归档事件'"
      :subtitle="reviseTarget ? '通过 expectedRevision 乐观锁写入新修订版本，保留完整审计链' : '在历史数据库写入不可篡改的带版本号评估事件'"
      @close="createEventOpen = false"
    >
      <div class="stack">
        <div class="grid grid-2">
          <div class="field">
            <label>传感器 *</label>
            <select v-model="createEventForm.sensorId">
              <option v-for="s in snapshot?.sensors ?? []" :key="s.id" :value="s.id">
                {{ s.name }} ({{ s.id }})
              </option>
            </select>
          </div>
          <div class="field">
            <label>关联数据指标（可选）</label>
            <input v-model="createEventForm.dataType" type="text" class="mono" placeholder="velocity_x_rms" />
          </div>
        </div>
        <div class="grid grid-2">
          <div class="field">
            <label>开始时间 *</label>
            <input v-model="createEventForm.startInput" type="datetime-local" step="1" class="mono" />
          </div>
          <div class="field">
            <label>结束时间 *</label>
            <input v-model="createEventForm.endInput" type="datetime-local" step="1" class="mono" />
          </div>
        </div>
        <div class="grid grid-2">
          <div class="field">
            <label>评估结论 *</label>
            <select v-model="createEventForm.assessment">
              <option v-for="(lbl, k) in ASSESSMENT_LABELS" :key="k" :value="k">{{ lbl }}</option>
            </select>
          </div>
          <div class="field">
            <label>严重程度 *</label>
            <select v-model="createEventForm.severity">
              <option v-for="(lbl, k) in SEVERITY_LABELS" :key="k" :value="k">{{ lbl }}</option>
            </select>
          </div>
        </div>
        <div class="field">
          <label>事件类型编码 *</label>
          <input v-model="createEventForm.eventType" type="text" class="mono" />
        </div>
        <div class="field">
          <label>事件说明</label>
          <textarea v-model="createEventForm.description" rows="2" placeholder="描述异常现象或诊断结论…" />
        </div>
        <div class="grid grid-2">
          <div class="field">
            <label>登记人 *</label>
            <input v-model="createEventForm.actor" type="text" />
          </div>
          <div class="field">
            <label>操作原因 *</label>
            <input v-model="createEventForm.reason" type="text" />
          </div>
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="createEventOpen = false">取消</button>
        <button type="button" class="btn btn-primary" :disabled="busy" @click="submitCreateEvent">
          {{ reviseTarget ? "提交修订版本" : "写入 Replay 事件" }}
        </button>
      </template>
    </ModalDialog>

    <!-- Event Note Modal -->
    <ModalDialog
      :open="noteModalOpen"
      title="补充 Replay 事件备注"
      :subtitle="noteTarget?.id"
      @close="noteModalOpen = false"
    >
      <div class="field">
        <label>备注内容 *</label>
        <textarea v-model="noteText" rows="3" />
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="noteModalOpen = false">取消</button>
        <button type="button" class="btn btn-primary" :disabled="busy" @click="submitEventNote">
          保存备注
        </button>
      </template>
    </ModalDialog>

    <!-- Event Evidence Modal -->
    <ModalDialog
      :open="evidenceModalOpen"
      title="事件区间关联证据数据"
      :subtitle="evidenceEvent ? `${evidenceEvent.sensorId} · ${formatTimestampUs(evidenceEvent.startUs)} ~ ${formatTimestampUs(evidenceEvent.endUs)}` : ''"
      max-width="720px"
      @close="evidenceModalOpen = false"
    >
      <div v-if="loadingEvidence" class="empty-state">加载证据记录中…</div>
      <div v-else-if="evidenceRecords.length === 0" class="empty-state">
        该事件时间段内未检索到对应历史记录。
      </div>
      <div v-else class="table-wrap">
        <table class="data-table">
          <thead>
            <tr>
              <th>时间</th>
              <th>指标</th>
              <th>数值 / 大小</th>
              <th>来源</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="r in evidenceRecords" :key="r.id">
              <td class="mono small">{{ formatTimestampUs(r.timestampUs) }}</td>
              <td>{{ metricLabel(r.dataType) }}</td>
              <td class="mono">
                {{ r.kind === "scalar" ? `${formatNumber(r.value, 3)} ${r.unit}` : `波形块 ${r.blockBytes} B` }}
              </td>
              <td class="small muted">{{ r.source }}</td>
            </tr>
          </tbody>
        </table>
      </div>
      <template v-if="evidenceEvent" #footer>
        <button type="button" class="btn btn-secondary" @click="evidenceModalOpen = false">关闭</button>
        <button
          type="button"
          class="btn btn-primary"
          @click="
            evidenceModalOpen = false;
            router.push({
              name: 'sensor-workbench',
              params: { id: evidenceEvent.sensorId },
              query: {
                tab: 'history',
                ...(evidenceEvent.dataType ? { dataType: evidenceEvent.dataType } : {}),
                startUs: String(evidenceEvent.startUs),
                endUs: String(evidenceEvent.endUs),
              },
            });
          "
        >
          <History :size="14" />
          进入传感器历史回放
        </button>
      </template>
    </ModalDialog>
  </div>
</template>
