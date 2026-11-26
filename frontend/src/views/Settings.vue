<script setup lang="ts">
import { vSelectionRail } from "../appearance/selectionRail";
import { computed, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  Bell,
  ScrollText,
  Settings2,
  Download,
  Check,
  RefreshCw,
  TriangleAlert,
  ArrowUpRight,
} from "lucide-vue-next";
import { capabilityReason, api, downloadJson, isMock, perform, store } from "../store";
import { formatTime } from "../domain";
import StatusPill from "../components/StatusPill.vue";
import Modal from "../components/Modal.vue";
import GlassSettings from "../components/GlassSettings.vue";
import AppearanceSettings from "../components/AppearanceSettings.vue";
import ReadabilitySettings from "../components/ReadabilitySettings.vue";
import ToolbarSettings from "../components/ToolbarSettings.vue";
import BackgroundSettings from "../components/BackgroundSettings.vue";
import DevelopmentScenarios from "../components/DevelopmentScenarios.vue";
import IconSettings from "../components/IconSettings.vue";
import DeviceOperations from "../components/DeviceOperations.vue";
import { confirmMonitoringAlarm } from "../api/http";
const route = useRoute();
const router = useRouter();
const validTab = (v: unknown) =>
  ["alarms", "operations", "system"].includes(String(v)) ? String(v) : "alarms";
const validFilter = (v: unknown) =>
  ["all", "pending", "done"].includes(String(v)) ? String(v) : "all";
const tab = ref(validTab(route.query.tab));
const filter = ref(validFilter(route.query.filter));
watch([tab, filter], () => {
  void router.replace({
    query: { ...route.query, tab: tab.value, filter: filter.value },
  });
});
watch(
  () => route.query,
  (query) => {
    tab.value = validTab(query.tab);
    filter.value = validFilter(query.filter);
  },
);
const acknowledging = ref("");
const acknowledgmentNotes = ref<Record<string, string>>({});
const recordPage = ref(1);
const pageSize = 30;
const operations = computed(() =>
  store.data!.operations.slice(
    (recordPage.value - 1) * pageSize,
    recordPage.value * pageSize,
  ),
);
const reset = ref(false);
const busy = ref(false);
const data = computed(() => store.data!);
const alarms = computed(() =>
  data.value.alarms.filter(
    (a) =>
      filter.value === "all" ||
      (filter.value === "pending" ? !a.acknowledged : a.acknowledged),
  ),
);
async function acknowledge(id: string) {
  if (acknowledging.value) return;
  acknowledging.value = id;
  await perform(
    () => isMock ? api.acknowledgeAlarm(id) : confirmMonitoringAlarm(id, acknowledgmentNotes.value[id]?.trim() || ""),
    "告警已确认，诊断状态仍由实时数据决定",
  );
  acknowledging.value = "";
}
function evidence(id: string, startUs: number, endUs: number, dataType?: string) {
  return { path: `/sensors/${id}`, query: { tab: "history", startUs: Math.max(0, startUs - 30_000_000),
    endUs: Math.max(endUs, startUs + 1) + 30_000_000, dataType } };
}
async function resetData() {
  busy.value = true;
  if (await perform(() => api.resetDemo(), "演示数据已恢复初始状态"))
    reset.value = false;
  busy.value = false;
}
</script>
<template>
  <div
    class="settings-tabs"
    v-selection-rail="{ value: tab, selector: 'button.active' }"
    data-selection-reveal=".alarm-results .section-heading, .table-wrap th, .readability-heading"
  >
    <button :class="{ active: tab === 'alarms' }" @click="tab = 'alarms'">
      <Bell :size="17" />告警记录 <span>{{ data.alarms.length }}</span></button
    ><button
      :class="{ active: tab === 'operations' }"
      @click="tab = 'operations'"
    >
      <ScrollText :size="17" />操作记录</button
    ><button :class="{ active: tab === 'system' }" @click="tab = 'system'">
      <Settings2 :size="17" />系统设置
    </button>
  </div>
  <template v-if="tab === 'alarms'"
    ><div class="page-toolbar">
      <div
        class="segmented"
        role="group"
        aria-label="告警状态筛选"
        v-selection-rail="{ value: filter, selector: 'button.selected' }"
        data-selection-reveal=".alarm-results .section-heading, .alarm-results .empty-state > h3"
      >
        <button
          v-for="f in [
            { id: 'all', label: '全部' },
            { id: 'pending', label: '待确认' },
            { id: 'done', label: '已确认' },
          ]"
          :key="f.id"
          :class="{ selected: filter === f.id }"
          :aria-pressed="filter === f.id"
          @click="filter = f.id"
        >
          {{ f.label }}
        </button>
      </div>
      <button
        class="button secondary"
        @click="
          downloadJson('edgesense-alarms.json', {
            simulated: isMock,
            alarms: data.alarms,
          })
        "
      >
        <Download :size="16" />导出记录
      </button>
    </div>
    <div class="alarm-results" data-motion-local>
      <div v-if="!alarms.length" class="glass empty-state">
        <Check :size="30" />
        <h3>没有符合条件的告警</h3>
        <p>新的异常提醒会显示在这里。</p>
      </div>
      <article v-for="alarm in alarms" :key="alarm.id" class="glass alarm-card">
        <span class="alarm-icon"><TriangleAlert :size="25" /></span>
        <div class="grow">
          <div class="section-heading">
            <h3>{{ alarm.title }}</h3>
            <StatusPill :tone="alarm.acknowledged ? 'unknown' : 'warning'">{{
              alarm.acknowledged ? "已确认" : "待确认"
            }}</StatusPill>
          </div>
          <p>{{ alarm.detail }}</p>
          <p class="event-condition">
            <StatusPill
              :tone="
                alarm.condition === 'active'
                  ? alarm.severity || 'warning'
                  : 'unknown'
              "
              >{{
                alarm.condition === "active"
                  ? "异常持续"
                  : alarm.condition === "recovered"
                    ? "已恢复"
                    : "恢复状态未知"
              }}</StatusPill
            >
            <span
              >{{ alarm.severity === "critical" ? "严重" : "需关注" }} · 累计
              {{ alarm.occurrences ?? 1 }} 次</span
            >
          </p>
          <p class="small muted">
            首次 {{ formatTime(alarm.firstAt || alarm.at, true) }} · 最近
            {{ formatTime(alarm.lastAt || alarm.at, true)
            }}<span v-if="alarm.recoveredAt">
              · 恢复 {{ formatTime(alarm.recoveredAt, true) }}</span
            >
          </p>
          <p class="small muted">处理备注：{{ alarm.note || "未提供" }}</p>
          <div class="alarm-meta">
            <span>{{ formatTime(alarm.at, true) }}</span
            ><span>{{ alarm.source }}</span
            ><RouterLink v-if="!isMock && alarm.startUs !== undefined && alarm.endUs !== undefined"
              :to="evidence(alarm.sensorId, alarm.startUs, alarm.endUs, alarm.dataType)">查看前后数据 <ArrowUpRight :size="12" /></RouterLink
            ><RouterLink v-else
              :to="`/diagnostics?sensor=${encodeURIComponent(alarm.sensorId)}&returnTo=${encodeURIComponent(route.fullPath)}`"
              >{{
                data.sensors.find((s) => s.id === alarm.sensorId)?.port ||
                "测点已移除"
              }}
              <ArrowUpRight :size="12"
            /></RouterLink>
          </div>
          <label v-if="!isMock && !alarm.acknowledged && !capabilityReason('alarmAcknowledgement')">
            处理备注 <input v-model="acknowledgmentNotes[alarm.id]" maxlength="150" />
          </label>
          <button
            v-if="!alarm.acknowledged"
            class="button secondary"
            :disabled="!!capabilityReason('alarmAcknowledgement') || !!acknowledging"
            :title="capabilityReason('alarmAcknowledgement')"
            @click="acknowledge(alarm.id)"
          >
            <Check :size="15" />确认已查看
          </button>
        </div>
      </article>
    </div>
    <div class="inline-info">
      {{ capabilityReason("alarmAcknowledgement") || "确认告警仅标记为已查看，不会清除实时异常状态。" }}
    </div></template
  >
  <template v-if="tab === 'operations'"
    ><div class="page-toolbar">
      <p class="muted">最近 {{ data.operations.length }} 条操作</p>
      <button
        class="button secondary"
        @click="
          downloadJson('edgesense-operations.json', {
            simulated: isMock,
            operations: data.operations,
          })
        "
      >
        <Download :size="16" />导出记录
      </button>
    </div>
    <div class="glass table-wrap">
      <table>
        <thead>
          <tr>
            <th>时间</th>
            <th>操作内容</th>
            <th>环境</th>
          </tr>
        </thead>
        <tbody>
          <tr v-for="op in operations" :key="op.id">
            <td class="mono">{{ formatTime(op.at, true) }}</td>
            <td>
              {{ op.message }}
              <details v-if="op.state">
                <summary>{{ { pending: '等待完成', succeeded: '任务已完成', failed: '任务失败', unknown: '任务结果待核实' }[op.state] }}</summary>
                <dl v-if="op.readback && Object.keys(op.readback).length">
                  <div v-for="(entry, key) in op.readback" :key="key">
                    <dt>{{ key }}</dt><dd>{{ entry.value }} · {{ formatTime(entry.at, true) }}</dd>
                  </div>
                </dl>
                <p v-else class="small muted">无可展示的属性读回。</p>
              </details>
            </td>
            <td>
              <span class="tiny-tag">{{
                isMock ? "本地模拟" : "边缘设备"
              }}</span>
            </td>
          </tr>
        </tbody>
      </table>
    </div>
    <div class="page-toolbar">
      <button
        class="button secondary"
        :disabled="recordPage <= 1"
        @click="recordPage--"
      >
        上一页</button
      ><span
        >第 {{ recordPage }} /
        {{ Math.max(1, Math.ceil(data.operations.length / pageSize)) }} 页</span
      ><button
        class="button secondary"
        :disabled="recordPage * pageSize >= data.operations.length"
        @click="recordPage++"
      >
        下一页
      </button>
    </div>
    <p v-if="!data.operations.length" class="notice">
      尚无操作记录。
    </p></template
  >
  <div v-if="tab === 'system'" class="settings-panels">
    <DevelopmentScenarios />
    <ToolbarSettings />
    <ReadabilitySettings />
    <AppearanceSettings />
    <IconSettings />
    <BackgroundSettings />
    <GlassSettings />
    <DeviceOperations v-if="!isMock" :history="data.serviceCapabilities?.history === true" />
    <section class="glass settings-panel">
      <h2 data-motion-reveal>设备与连接</h2>
      <dl class="review-list">
        <div>
          <dt>产品</dt>
          <dd>EdgeSense Gateway</dd>
        </div>
        <div>
          <dt>目标平台</dt>
          <dd>RK3588 · Linux</dd>
        </div>
        <div>
          <dt>云平台</dt>
          <dd>待接入 · 本地监测可独立使用</dd>
        </div>
        <div>
          <dt>前端版本</dt>
          <dd>0.1.0</dd>
        </div>
        <div>
          <dt>数据来源</dt>
          <dd>{{ isMock ? "浏览器本地模拟" : "HTTP 后端服务" }}</dd>
        </div>
        <div>
          <dt>后端连接</dt>
          <dd>
            {{
              isMock
                ? "C++ 后端尚未接入"
                : store.syncing
                  ? "已连接"
                  : "连接中断"
            }}
          </dd>
        </div>
      </dl>
      <div class="notice">
        {{
          isMock
            ? "配置与演示记录保存在当前浏览器。本机与电脑之间尚无真实数据同步。"
            : "配置由后端统一管理。页面定期同步服务状态。"
        }}
      </div>
    </section>
    <section v-if="isMock" class="glass settings-panel">
      <h2 data-motion-reveal>演示数据</h2>
      <p class="muted">
        恢复初始机器、接口配置和示例告警。此操作只影响当前浏览器中的模拟数据。
      </p>
      <button
        class="button secondary"
        @click="
          downloadJson('edgesense-demo-config.json', { simulated: true, data })
        "
      >
        <Download :size="16" />导出演示配置</button
      ><button class="button secondary" :disabled="!!capabilityReason('demoReset')" :title="capabilityReason('demoReset')" @click="reset = true">
        <RefreshCw :size="16" />重置演示环境
      </button>
    </section>
  </div>
  <Modal
    v-model="reset"
    title="重置本地演示数据"
    description="将清除当前浏览器的演示配置、学习记录和操作记录，恢复初始示例。"
    ><template #footer
      ><button class="button secondary" @click="reset = false">取消</button
      ><button class="button primary" :disabled="busy" @click="resetData">
        {{ busy ? "重置中…" : "确认重置" }}
      </button></template
    ></Modal
  >
</template>
