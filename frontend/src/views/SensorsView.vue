<script setup lang="ts">
import { computed, ref } from "vue";
import { useRouter } from "vue-router";
import { Waves, Activity, Mic, History, SlidersHorizontal, Search } from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import { snapshot } from "../store/appStore";
import {
  CONNECTION_LABELS,
  MODE_LABELS,
  ROUTE_LABELS,
  formatNumber,
  formatRelativeAge,
} from "../utils/format";

const router = useRouter();
const filterState = ref<"all" | "online" | "offline">("all");
const query = ref("");

const sensors = computed(() => {
  const list = snapshot.value?.sensors ?? [];
  const q = query.value.trim().toLowerCase();
  return list.filter((s) => {
    if (filterState.value === "online" && !s.online) return false;
    if (filterState.value === "offline" && s.online) return false;
    if (!q) return true;
    return (
      s.name.toLowerCase().includes(q) ||
      s.id.toLowerCase().includes(q) ||
      s.port.toLowerCase().includes(q) ||
      s.point.toLowerCase().includes(q)
    );
  });
});

function go(id: string, tab: string) {
  void router.push({ name: "sensor-workbench", params: { id }, query: { tab } });
}
</script>

<template>
  <div class="stack">
    <div class="card card-compact">
      <div class="row-between">
        <div class="row">
          <button
            v-for="item in [
              { k: 'all', l: `全部 (${snapshot?.sensors.length ?? 0})` },
              { k: 'online', l: `在线 (${snapshot?.sensors.filter((s) => s.online).length ?? 0})` },
              { k: 'offline', l: `离线 (${snapshot?.sensors.filter((s) => !s.online).length ?? 0})` },
            ] as const"
            :key="item.k"
            type="button"
            class="btn btn-sm"
            :class="filterState === item.k ? 'btn-primary' : 'btn-secondary'"
            @click="filterState = item.k"
          >
            {{ item.l }}
          </button>
        </div>
        <div style="position: relative; min-width: 240px">
          <Search
            :size="15"
            style="position: absolute; left: 10px; top: 50%; transform: translateY(-50%); color: var(--muted)"
          />
          <input
            v-model="query"
            type="search"
            style="padding-left: 32px"
            placeholder="搜索传感器名称、ID 或 RS485 端口…"
          />
        </div>
      </div>
    </div>

    <div class="card" style="padding: 0; overflow: hidden">
      <div v-if="sensors.length === 0" class="empty-state">
        未找到符合筛选条件的传感器。
      </div>
      <div v-else class="table-wrap">
        <table class="data-table">
          <thead>
            <tr>
              <th>传感器 / 端口</th>
              <th>状态与链路</th>
              <th>采集模式 / 路线</th>
              <th>串口 / 采样率</th>
              <th>关键实时测值</th>
              <th>快捷入口</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="s in sensors" :key="s.id">
              <td>
                <div style="font-weight: 650">{{ s.name }}</div>
                <div class="mono small muted">
                  {{ s.id }} · {{ s.port }} · {{ s.model.toUpperCase() }}
                  <span v-if="s.point"> · {{ s.point }}</span>
                </div>
              </td>
              <td>
                <div class="stack" style="gap: 4px; align-items: flex-start">
                  <StatusBadge :tone="s.online ? 'ok' : 'neutral'" dot :pulse="s.online">
                    {{ s.online ? "在线" : "离线" }}
                  </StatusBadge>
                  <span class="small muted">
                    {{
                      s.acquisition
                        ? CONNECTION_LABELS[s.acquisition.connection] || s.acquisition.connection
                        : "未初始化"
                    }}
                  </span>
                </div>
              </td>
              <td>
                <div>
                  {{
                    s.acquisition
                      ? MODE_LABELS[s.acquisition.appliedMode] || s.acquisition.appliedMode
                      : "—"
                  }}
                </div>
                <div class="small muted">
                  当前路线：{{
                    s.acquisition
                      ? ROUTE_LABELS[s.acquisition.route] || s.acquisition.route
                      : "—"
                  }}
                  · {{ formatRelativeAge(s.featureAgeMs) }}
                </div>
              </td>
              <td class="mono small">
                <div>{{ s.baudRate ? `${s.baudRate.toLocaleString()} bps` : "—" }}</div>
                <div class="muted">{{ s.sampleRate ? `${s.sampleRate} Hz` : "—" }}</div>
              </td>
              <td class="mono small">
                <div>
                  温度 <strong>{{ formatNumber(s.temperatureC, 1) }}</strong> °C · 速度
                  <strong>{{ formatNumber(s.velocityRmsMax, 2) }}</strong> mm/s
                </div>
                <div class="muted">
                  加速度 {{ formatNumber(s.accelRmsMax, 2) }} m/s²
                  <template v-if="s.model === 'xyzs'">
                    · 声音 {{ formatNumber(s.soundRmsDb, 1) }} dB
                  </template>
                </div>
              </td>
              <td>
                <div class="row" style="gap: 6px">
                  <button type="button" class="btn btn-primary btn-sm" @click="go(s.id, 'signals')">
                    <Waves :size="13" />
                    波形
                  </button>
                  <button type="button" class="btn btn-secondary btn-sm" @click="go(s.id, 'features')">
                    <Activity :size="13" />
                    特征
                  </button>
                  <button
                    v-if="s.model === 'xyzs'"
                    type="button"
                    class="btn btn-secondary btn-sm"
                    @click="go(s.id, 'sound')"
                  >
                    <Mic :size="13" />
                    声音
                  </button>
                  <button type="button" class="btn btn-secondary btn-sm" @click="go(s.id, 'history')">
                    <History :size="13" />
                    回放
                  </button>
                  <button type="button" class="btn btn-secondary btn-sm" @click="go(s.id, 'config')">
                    <SlidersHorizontal :size="13" />
                    配置
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>
  </div>
</template>
