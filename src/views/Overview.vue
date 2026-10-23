<script setup lang="ts">
import { computed, ref } from "vue";
import { vSelectionRail } from "../appearance/selectionRail";
import {
  ArrowUpRight,
  ArrowRight,
  Activity,
  Cable,
  Cpu,
  TriangleAlert,
  ChevronRight,
  Factory,
  Radio,
  Clock3,
} from "lucide-vue-next";
import { store } from "../store";
import { colorTheme } from "../appearance/preferences";
import { getColorTheme } from "../appearance/themes";
import ThemeLandscape from "../components/ThemeLandscape.vue";
import ThemePattern from "../components/ThemePattern.vue";
import {
  formatTime,
  healthLabels,
  machineHealth,
  modeLabels,
  sensorHealth,
} from "../domain";
import StatusPill from "../components/StatusPill.vue";
import TrendChart from "../components/TrendChart.vue";
const data = computed(() => store.data!);
const landscape = computed(() => getColorTheme(colorTheme.value).landscape);
const artwork = computed(() => getColorTheme(colorTheme.value).artwork);
const online = computed(() =>
  data.value.sensors.filter((s) => s.enabled && s.online),
);
const monitoring = computed(() =>
  data.value.sensors.filter((s) => s.monitoring),
);
const alarms = computed(() => data.value.alarms.filter((a) => !a.acknowledged));
const range = ref("1h");
const selected = ref("sensor-1");
const current = computed(
  () =>
    data.value.sensors.find((s) => s.id === selected.value) ||
    data.value.sensors[0]!,
);
</script>
<template>
  <section class="overview-top">
    <div
      class="hero-card glass"
      :class="{ 'story-hero': landscape || artwork }"
    >
      <div class="hero-copy">
        <span class="hero-label"><span class="live-dot" /> 设备监测进行中</span>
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
    <div class="overview-summary">
      <div class="summary-title">
        <span>系统概况</span><span class="live-text"><i /> LIVE</span>
      </div>
      <div class="summary-stat">
        <span class="stat-icon mint"><Cable :size="20" /></span>
        <div class="stat-label">
          <p>在线传感器</p>
          <span>{{ data.sensors.length - online.length }} 个待配置</span>
        </div>
        <strong
          >{{ online.length
          }}<small> / {{ data.sensors.length }}</small></strong
        >
      </div>
      <div class="summary-stat">
        <span class="stat-icon blue"><Cpu :size="20" /></span>
        <div class="stat-label">
          <p>AI 监测测点</p>
          <span>持续感知设备运行</span>
        </div>
        <strong>{{ monitoring.length }}<small> 个</small></strong>
      </div>
      <RouterLink to="/settings?tab=alarms" class="summary-stat"
        ><span class="stat-icon amber"><TriangleAlert :size="20" /></span>
        <div class="stat-label">
          <p>待处理提醒</p>
          <span>查看告警记录 <ArrowUpRight :size="11" /></span>
        </div>
        <strong>{{ alarms.length }}<small> 条</small></strong>
      </RouterLink>
    </div>
  </section>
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
        v-for="(machine, i) in data.machines"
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
            :tone="machineHealth(machine, data.sensors, store.syncing)"
            >{{
              healthLabels[machineHealth(machine, data.sensors, store.syncing)]
            }}</StatusPill
          >
        </div>
        <TrendChart
          compact
          :warning="
            machineHealth(machine, data.sensors, store.syncing) === 'warning'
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
  <section class="overview-bottom">
    <div class="glass chart-card">
      <div class="section-heading" data-motion-reveal>
        <div>
          <h2>实时振动趋势</h2>
          <p class="small muted">
            加速度有效值 · g <span class="chart-demo-label">模拟趋势</span>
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
      <div class="chart-select-row">
        <select v-model="selected" aria-label="趋势测点">
          <option v-for="s in online" :key="s.id" :value="s.id">
            {{ s.name }} · {{ s.port }}
          </option></select
        ><span class="chart-current" :data-motion-key="selected"
          >{{ current.rms.toFixed(2) }} <small>g</small></span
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
          <p>AI 异常检测 · 待确认</p>
          <time>{{ formatTime(alarms[0]!.at) }}</time>
        </div>
      </div>
      <div class="event-item">
        <span class="event-icon mint"><Activity :size="16" /></span>
        <div>
          <strong>传感器持续采集中</strong>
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
            <th>振动有效值</th>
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
              {{ s.mode === "raw" ? "—" : s.temperature.toFixed(1) }}
              <span v-if="s.mode !== 'raw'" class="muted">°C</span>
            </td>
            <td>{{ s.rms.toFixed(2) }} <span class="muted">g</span></td>
            <td>
              <StatusPill :tone="sensorHealth(s, Date.now(), store.syncing)">{{
                healthLabels[sensorHealth(s, Date.now(), store.syncing)]
              }}</StatusPill>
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
