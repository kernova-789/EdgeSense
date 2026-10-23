<script setup lang="ts">
import { computed, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  Cable,
  ArrowUpRight,
  Activity,
  Settings2,
  Radio,
} from "lucide-vue-next";
import { isMock, store } from "../store";
import { sensorRuntime } from "../runtime";
import { modeLabels } from "../domain";
import StatusPill from "../components/StatusPill.vue";
const route = useRoute();
const router = useRouter();
watch(
  () => route.query.id,
  (id) => {
    if (typeof id === "string")
      void router.replace({
        path: `/sensors/${encodeURIComponent(id)}`,
        query: { tab: "config" },
      });
  },
);
const allSensors = computed(() => store.data!.sensors);
const sensors = computed(() =>
  allSensors.value.filter(
    (s) =>
      route.query.filter !== "offline" ||
      (!!s.type &&
        sensorRuntime(s, store.data!, store.syncing, store.now).connection
          .key !== "online"),
  ),
);
function runtime(s: (typeof allSensors.value)[number]) {
  return sensorRuntime(s, store.data!, store.syncing, store.now);
}
const online = computed(
  () => sensors.value.filter((s) => s.enabled && s.online).length,
);
</script>
<template>
  <div v-if="route.query.filter === 'offline'" class="notice">
    当前筛选：未在线接口 <RouterLink to="/sensors">显示全部</RouterLink>
  </div>
  <div v-if="!sensors.length" class="glass empty-state">
    <Cable :size="30" />
    <h2>暂无符合条件的接口</h2>
    <p>接口由设备服务发现；尚未配置时可返回总览按清单操作。</p>
    <RouterLink class="button secondary" to="/">开始使用</RouterLink>
  </div>
  <div class="sensor-hub-metrics">
    <div class="glass">
      <Cable :size="21" /><span
        >已配置接口<strong
          >{{ sensors.filter((s) => s.type).length }}
          <small>/ {{ sensors.length }}</small></strong
        ></span
      >
    </div>
    <div class="glass">
      <Radio :size="21" /><span
        >在线传感器<strong
          >{{ store.syncing ? online : "—" }} <small>个</small></strong
        ></span
      >
    </div>
    <div class="glass">
      <Activity :size="21" /><span
        >数据来源<strong class="source-label">{{
          isMock ? "本地模拟" : store.syncing ? "边缘设备" : "连接中断"
        }}</strong></span
      >
    </div>
  </div>
  <div class="section-heading sensor-hub-heading" data-motion-reveal>
    <div>
      <h2>所有传感器</h2>
      <p class="small muted">选择一个接口，查看实时信号、频谱和 IIO 配置。</p>
    </div>
    <span class="tiny-tag">{{ sensors.length }} 个 RS485 接口</span>
  </div>
  <div class="sensor-hub-grid">
    <RouterLink
      v-for="s in sensors"
      :key="s.id"
      :to="`/sensors/${encodeURIComponent(s.id)}${s.type ? '' : '?tab=config'}`"
      class="glass sensor-hub-card"
      data-motion-reveal
      :aria-label="`查看${s.name}详情`"
    >
      <div class="card-top">
        <span class="port-id"><Cable :size="18" />{{ s.port }}</span
        ><StatusPill
          :tone="!s.type || !s.enabled ? 'unknown' : runtime(s).connection.tone"
          >{{
            !s.type
              ? "未配置"
              : !s.enabled
                ? "已停用"
                : runtime(s).connection.label
          }}</StatusPill
        >
      </div>
      <h3>{{ s.name }}</h3>
      <p class="sensor-hub-location">
        {{
          store.data!.machines.find((m) => m.id === s.machineId)?.name ||
          "尚未分配机器"
        }}<span v-if="s.point"> · {{ s.point }}</span>
      </p>
      <div v-if="s.type" class="sensor-hub-values">
        <div>
          <span>通信配置</span
          ><strong>{{ s.baudRate.toLocaleString() }} <small>bps</small></strong>
        </div>
        <div>
          <span>采样配置</span
          ><strong
            >{{ s.sampleRate.toLocaleString() }} <small>Hz</small></strong
          >
        </div>
        <div>
          <span>采集策略</span><strong>{{ modeLabels[s.mode] }}</strong>
        </div>
        <div>
          <span>AI 诊断</span
          ><StatusPill :tone="runtime(s).diagnosis.tone">{{
            runtime(s).diagnosis.label
          }}</StatusPill>
        </div>
      </div>
      <p v-if="s.type" class="small muted">
        {{ runtime(s).acquisition.label }} · {{ runtime(s).monitoring.label
        }}<br />{{ runtime(s).diagnosis.reason }}
      </p>
      <div v-else class="sensor-hub-unconfigured">
        <Settings2 :size="28" /><span>选择传感器型号并配置此接口</span>
      </div>
      <div class="sensor-hub-footer">
        <span>{{
          s.type
            ? store.data!.capabilities.find((c) => c.id === s.type)?.name
            : "支持按接口独立配置"
        }}</span
        ><span
          >{{ s.type ? "进入详情" : "配置接口" }}<ArrowUpRight :size="16"
        /></span>
      </div>
    </RouterLink>
  </div>
  <div class="inline-info telemetry-info">
    概览显示服务同步的接口配置与状态；详情页中的 IIO
    读回值用于确认当前实际工作参数。每个接口独立关联原始与特征 IIO 设备。
  </div>
</template>
