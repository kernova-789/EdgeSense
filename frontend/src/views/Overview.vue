<script setup lang="ts">
import { computed, ref } from "vue";
import { vSelectionRail } from "../appearance/selectionRail";
import {
  ArrowUpRight,
  ArrowRight,
  Activity,
  TriangleAlert,
  ChevronRight,
  Factory,
  Radio,
  Clock3,
} from "lucide-vue-next";
import GettingStarted from "../components/GettingStarted.vue";
import {
  runtimeSummary,
  runtimeMachineHealth,
  sensorRuntime,
} from "../runtime";
import { store, isMock } from "../store";
import { colorTheme } from "../appearance/preferences";
import { getColorTheme } from "../appearance/themes";
import ThemeLandscape from "../components/ThemeLandscape.vue";
import ThemePattern from "../components/ThemePattern.vue";
import {
  accelerationSI,
  formatTime,
  healthLabels,
  modeLabels,
  sensorHealth,
} from "../domain";
import StatusPill from "../components/StatusPill.vue";
import TrendChart from "../components/TrendChart.vue";
const data = computed(() => store.data!);
const landscape = computed(() => getColorTheme(colorTheme.value).landscape);
const artwork = computed(() => getColorTheme(colorTheme.value).artwork);
const online = computed(() =>
  data.value.sensors.filter(
    (s) =>
      s.enabled &&
      sensorRuntime(s, data.value, store.syncing, store.now).connection.key ===
        "online",
  ),
);
const alarms = computed(() => data.value.alarms.filter((a) => !a.acknowledged));
const summary = computed(() =>
  runtimeSummary(data.value, store.syncing, store.now),
);
const priorities = computed(() => [
  ...summary.value.attention,
  ...summary.value.unavailable.filter(
    (s) => !summary.value.attention.some((a) => a.sensor.id === s.sensor.id),
  ),
]);
const headline = computed(() =>
  !summary.value.configured
    ? "尚未配置监测"
    : summary.value.attention.length
      ? "发现异常，请检查"
      : !summary.value.enabled
        ? data.value.sensors.some((s) => s.monitoringState === "paused")
          ? "监测已暂停"
          : "尚未启用监测"
        : summary.value.valid < summary.value.enabled
          ? "部分结果不可用"
          : "监测结果有效",
);
const machines = computed(() =>
  [...data.value.machines].sort((a, b) => {
    const rank = { critical: 0, warning: 1, unknown: 2, normal: 3 };
    return (
      rank[runtimeMachineHealth(a, data.value, store.syncing, store.now)] -
      rank[runtimeMachineHealth(b, data.value, store.syncing, store.now)]
    );
  }),
);
const range = ref("1h");
const selected = ref("sensor-1");
const current = computed(
  () => online.value.find((s) => s.id === selected.value) || online.value[0],
);
</script>
<template>
  <section class="glass operational-summary" aria-label="当前监测概况">
    <div>
      <span class="eyebrow">运行概况</span>
      <h2>{{ headline }}</h2>
      <p class="small muted">
        配置、采集与诊断独立计数 · {{ isMock ? "本地模拟" : "设备服务" }}
      </p>
    </div>
    <RouterLink to="/sensors"
      ><strong>{{ summary.online }} / {{ summary.configured }}</strong
      ><span>在线 / 已配置</span></RouterLink
    >
    <RouterLink to="/diagnostics"
      ><strong>{{ summary.enabled }}</strong
      ><span>已启用监测</span></RouterLink
    >
    <RouterLink to="/diagnostics?view=valid"
      ><strong>{{ summary.valid }}</strong
      ><span>有效诊断结果</span></RouterLink
    >
    <RouterLink to="/settings?tab=alarms&filter=pending"
      ><strong>{{ alarms.length }}</strong
      ><span>未查看事件</span></RouterLink
    >
  </section>
  <section
    v-if="priorities.length"
    class="glass operational-attention"
    aria-label="优先检查"
  >
    <h3>优先检查 · {{ priorities.length }} 个测点</h3>
    <div class="attention-links">
      <RouterLink
        v-for="item in priorities.slice(0, 3)"
        :key="item.sensor.id"
        :to="`/diagnostics?sensor=${encodeURIComponent(item.sensor.id)}&from=overview`"
        ><StatusPill :tone="item.diagnosis.tone">{{
          item.diagnosis.label
        }}</StatusPill
        ><strong>{{ item.sensor.name }}</strong
        ><ArrowUpRight :size="16" /><span class="small">{{
          item.diagnosis.reason
        }}</span></RouterLink
      >
    </div>
    <RouterLink
      v-if="priorities.length > 3"
      class="text-button"
      to="/diagnostics"
      >查看全部诊断测点 →</RouterLink
    >
  </section>
  <div v-else-if="!summary.configured" class="notice">
    <strong>还没有配置接口。</strong> 请按开始使用清单添加机器并配置接口。
  </div>
  <GettingStarted />
  <section class="section-block">
    <div class="section-heading" data-motion-reveal>
      <h2>
        机器状态 <span class="count-label">{{ data.machines.length }}</span>
      </h2>
      <RouterLink to="/machines" class="text-button"
        >管理机器 <ArrowRight :size="15"
      /></RouterLink>
    </div>
    <div class="machine-grid">
      <RouterLink
        v-for="(machine, i) in machines"
        :key="machine.id"
        :to="`/machines?id=${machine.id}`"
        class="machine-card glass"
        ><div class="card-top" data-motion-reveal>
          <div class="machine-identity">
            <span class="machine-icon"><Factory :size="21" /></span>
            <div>
              <h3>{{ machine.name }}</h3>
              <p>{{ machine.location }}</p>
            </div>
          </div>
          <StatusPill
            :tone="
              runtimeMachineHealth(machine, data, store.syncing, store.now)
            "
            >{{
              healthLabels[
                runtimeMachineHealth(machine, data, store.syncing, store.now)
              ]
            }}</StatusPill
          >
        </div>
        <span class="small muted">示例趋势 · 非实时机器数据</span>
        <TrendChart
          compact
          :warning="
            runtimeMachineHealth(machine, data, store.syncing, store.now) ===
            'warning'
          "
          :variant="i + 1" />
        <div class="machine-card-bottom">
          <span
            ><Radio :size="14" />
            {{ data.sensors.filter((s) => s.machineId === machine.id).length }}
            个测点</span
          ><span>查看详情 <ArrowUpRight :size="14" /></span></div
      ></RouterLink>
    </div>
  </section>
  <section class="overview-top">
    <div
      class="hero-card glass"
      :class="{ 'story-hero': landscape || artwork }"
    >
      <div class="hero-copy">
        <span class="hero-label"><span class="live-dot" /> {{ headline }}</span>
        <h2 v-if="landscape === 'confluence'">
          汇聚每个信号，<br /><span>看见运行全貌。</span>
        </h2>
        <h2 v-else-if="landscape === 'summit'">
          步步洞察，<br /><span>向稳健攀登。</span>
        </h2>
        <h2 v-else>感知变化，<br />让运行更<span>从容。</span></h2>
        <p>
          {{ data.machines.length }} 台机器已纳入监测 ·
          {{ online.length }} 个传感器在线
        </p>
        <RouterLink to="/diagnostics" class="button primary"
          >查看诊断 <ArrowUpRight :size="16"
        /></RouterLink>
      </div>
      <div
        v-if="landscape"
        class="hero-landscape"
        :data-landscape="landscape"
        aria-hidden="true"
      >
        <ThemeLandscape :variant="landscape" /><span
          class="hero-landscape-caption"
          >{{
            landscape === "confluence"
              ? "CONFLUENCE / 海纳百川"
              : "ASCENT / 勇攀高峰"
          }}</span
        >
      </div>
      <div
        v-else-if="artwork"
        class="hero-landscape balanced-hero-art"
        :data-artwork="artwork"
        aria-hidden="true"
      >
        <ThemePattern :variant="artwork" /><span
          class="hero-landscape-caption"
          >{{ getColorTheme(colorTheme).name }}</span
        >
      </div>
      <div v-else class="hero-signal" aria-hidden="true">
        <div class="signal-ring ring-1" />
        <div class="signal-ring ring-2" />
        <div class="signal-ring ring-3" />
        <div class="signal-core">
          <Activity :size="54" :stroke-width="1.3" />
        </div>
        <span class="signal-tag signal-tag-top"><i /> SENSING</span
        ><span class="signal-tag signal-tag-bottom">EDGE AI <span>●</span></span
        ><svg viewBox="0 0 330 150">
          <path d="M0 78H75l12-16 12 33 18-60 22 89 21-71 13 25h157" />
        </svg>
      </div>
    </div>
  </section>
  <section class="overview-bottom">
    <div v-if="current" class="glass chart-card">
      <div class="section-heading" data-motion-reveal>
        <div>
          <h2>示例振动趋势</h2>
          <p class="small muted">
            加速度有效值 · m/s² <span class="chart-demo-label">模拟趋势</span>
          </p>
        </div>
        <div
          class="segmented compact-tabs"
          role="group"
          aria-label="振动趋势时间范围"
          v-selection-rail="{ value: range, selector: 'button.selected' }"
          data-selection-reveal=".chart-card > .trend-chart"
        >
          <button
            v-for="r in ['1h', '6h', '24h']"
            :key="r"
            :class="{ selected: range === r }"
            :aria-pressed="range === r"
            @click="range = r"
          >
            {{ r }}
          </button>
        </div>
      </div>
      <p class="small muted">
        下方曲线为固定生成的示例趋势，不是连续采集历史。右侧数值为最近收到的快照值（{{
          formatTime(data.updatedAt)
        }}）。
      </p>
      <div class="chart-select-row">
        <select v-model="selected" aria-label="趋势测点">
          <option v-for="s in online" :key="s.id" :value="s.id">
            {{ s.name }} · {{ s.port }}
          </option></select
        ><span class="chart-current" :data-motion-key="selected"
          >{{
            Number.isFinite(current.rms)
              ? accelerationSI(current)?.toFixed(2)
              : "—"
          }}
          <small>m/s²</small></span
        >
      </div>
      <TrendChart
        :range="range"
        :warning="
          sensorHealth(current, Date.now(), store.syncing) === 'warning'
        "
        :variant="Number(current.id.slice(-1))"
      />
    </div>
    <div class="glass event-card">
      <div class="section-heading" data-motion-reveal>
        <h2>最新动态</h2>
        <RouterLink to="/settings" class="text-button"
          ><ArrowUpRight :size="17"
        /></RouterLink>
      </div>
      <div v-if="alarms.length" class="event-item">
        <span class="event-icon amber"><TriangleAlert :size="16" /></span>
        <div>
          <strong>{{ alarms[0]!.title }}</strong>
          <p>{{ alarms[0]!.source }} · {{ alarms[0]!.acknowledged ? '已确认' : '待确认' }}</p>
          <time>{{ formatTime(alarms[0]!.at) }}</time>
        </div>
      </div>
      <div class="event-item">
        <span class="event-icon mint"><Activity :size="16" /></span>
        <div>
          <strong>{{ headline }}</strong>
          <p>{{ online.length }} 个接口连接正常</p>
          <time>{{ formatTime(data.updatedAt) }}</time>
        </div>
      </div>
      <div
        v-for="op in data.operations.slice(0, 1)"
        :key="op.id"
        class="event-item"
        data-motion-enter
      >
        <span class="event-icon blue"><Clock3 :size="16" /></span>
        <div>
          <strong>{{ op.message }}</strong
          ><time>{{ formatTime(op.at) }}</time>
        </div>
      </div>
    </div>
  </section>
  <section class="section-block">
    <div class="section-heading" data-motion-reveal>
      <h2>测点速览</h2>
      <RouterLink to="/sensors" class="text-button"
        >全部传感器 <ArrowRight :size="15"
      /></RouterLink>
    </div>
    <div class="glass table-wrap">
      <table>
        <thead>
          <tr>
            <th>传感器 / 测点</th>
            <th>接口</th>
            <th>采集模式</th>
            <th>温度</th>
            <th>振动有效值 · m/s²</th>
            <th>监测状态</th>
            <th />
          </tr>
        </thead>
        <tbody>
          <tr v-for="s in online" :key="s.id">
            <td>
              <strong>{{ s.name }}</strong
              ><small>{{
                data.machines.find((m) => m.id === s.machineId)?.name
              }}</small>
            </td>
            <td class="mono">{{ s.port }}</td>
            <td>{{ modeLabels[s.mode] }}</td>
            <td>
              {{
                s.mode === "raw" ||
                s.temperature === null ||
                !Number.isFinite(s.temperature)
                  ? "—"
                  : s.temperature.toFixed(1)
              }}
              <span v-if="s.mode !== 'raw'" class="muted">°C</span>
            </td>
            <td>
              {{ Number.isFinite(s.rms) ? accelerationSI(s)?.toFixed(2) : "—" }}
              <span class="muted">m/s²</span>
            </td>
            <td>
              <StatusPill
                :tone="
                  sensorRuntime(s, data, store.syncing, store.now).diagnosis
                    .tone
                "
                >{{
                  healthLabels[
                    sensorRuntime(s, data, store.syncing, store.now).diagnosis
                      .tone
                  ]
                }}</StatusPill
              >
            </td>
            <td>
              <RouterLink
                :to="`/sensors?id=${s.id}`"
                class="icon-button"
                :aria-label="`配置${s.name}`"
                ><ChevronRight :size="18"
              /></RouterLink>
            </td>
          </tr>
        </tbody>
      </table>
    </div>
  </section>
</template>
