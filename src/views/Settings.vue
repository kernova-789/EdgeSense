<script setup lang="ts">
import { computed, ref } from "vue";
import { useRoute } from "vue-router";
import {
  Bell,
  ScrollText,
  Settings2,
  Download,
  Check,
  Sun,
  Moon,
  Monitor,
  RefreshCw,
  TriangleAlert,
  ArrowUpRight,
} from "lucide-vue-next";
import { api, downloadJson, isMock, perform, setTheme, store } from "../store";
import { formatTime } from "../domain";
import StatusPill from "../components/StatusPill.vue";
import Modal from "../components/Modal.vue";
const route = useRoute();
const tab = ref(String(route.query.tab || "alarms"));
const filter = ref("all");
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
  await perform(
    () => api.acknowledgeAlarm(id),
    "告警已确认，诊断状态仍由实时数据决定",
  );
}
async function resetData() {
  busy.value = true;
  if (await perform(() => api.resetDemo(), "演示数据已恢复初始状态"))
    reset.value = false;
  busy.value = false;
}
</script>
<template>
  <div class="settings-tabs">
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
      <div class="segmented">
        <button
          v-for="f in [
            { id: 'all', label: '全部' },
            { id: 'pending', label: '待确认' },
            { id: 'done', label: '已确认' },
          ]"
          :key="f.id"
          :class="{ selected: filter === f.id }"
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
        <div class="alarm-meta">
          <span>{{ formatTime(alarm.at, true) }}</span
          ><span>{{ alarm.source }}</span
          ><RouterLink :to="`/sensors?id=${alarm.sensorId}`"
            >{{ data.sensors.find((s) => s.id === alarm.sensorId)?.port }}
            <ArrowUpRight :size="12"
          /></RouterLink>
        </div>
        <button
          v-if="!alarm.acknowledged"
          class="button secondary"
          @click="acknowledge(alarm.id)"
        >
          <Check :size="15" />确认已查看
        </button>
      </div>
    </article>
    <div class="inline-info">
      确认告警仅标记为已查看，不会清除实时异常状态。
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
          <tr v-for="op in data.operations" :key="op.id">
            <td class="mono">{{ formatTime(op.at, true) }}</td>
            <td>{{ op.message }}</td>
            <td>
              <span class="tiny-tag">{{
                isMock ? "本地模拟" : "边缘设备"
              }}</span>
            </td>
          </tr>
        </tbody>
      </table>
    </div></template
  >
  <div v-if="tab === 'system'" class="settings-panels">
    <section class="glass settings-panel">
      <div class="section-heading">
        <div>
          <h2>外观</h2>
          <p class="muted small">选择适合当前环境的显示模式。</p>
        </div>
        <Monitor :size="22" class="muted" />
      </div>
      <div class="theme-options">
        <button
          :class="{ selected: store.theme === 'light' }"
          @click="setTheme('light')"
        >
          <div class="theme-preview light-preview">
            <span />
            <div><i /><i /><i /></div>
          </div>
          <span
            ><Sun :size="16" />浅色模式
            <Check v-if="store.theme === 'light'" :size="16"
          /></span></button
        ><button
          :class="{ selected: store.theme === 'dark' }"
          @click="setTheme('dark')"
        >
          <div class="theme-preview dark-preview">
            <span />
            <div><i /><i /><i /></div>
          </div>
          <span
            ><Moon :size="16" />深色模式
            <Check v-if="store.theme === 'dark'" :size="16"
          /></span>
        </button>
      </div>
    </section>
    <section class="glass settings-panel">
      <h2>设备与连接</h2>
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
      <h2>演示数据</h2>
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
      ><button class="button secondary" @click="reset = true">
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
