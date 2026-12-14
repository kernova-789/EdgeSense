<script setup lang="ts">
import { computed, ref } from "vue";
import { ChevronRight, Plus, Waves } from "lucide-vue-next";
import { snapshot, monitoringState, connectionError, onlineSensorsCount } from "../store/appStore";
import { motorLabels, motorStatus } from "../utils/motorStatus";
import { WORK_KIND_LABELS, metricLabel } from "../utils/format";

const filter = ref<keyof typeof motorLabels>("all");
const cards = computed(() => {
  const data = snapshot.value;
  if (!data) return [];
  const recent = new Map(monitoringState.value?.work.map(w => [w.machineId, w]));
  return data.machines.map(m => motorStatus(m, data, recent.get(m.id), !!connectionError.value));
});
const visible = computed(() => cards.value.filter(c => filter.value === "all" || filter.value === c.status));
</script>

<template>
  <div v-if="!snapshot" class="card empty-state">{{ connectionError ? "等待恢复连接" : "正在读取电机状态…" }}</div>
  <section v-else-if="!cards.length" class="card empty-state setup-guide">
    <h2>{{ snapshot.serviceCapabilities.assetManagement ? "还没有电机" : "电机台账未启用" }}</h2>
    <p v-if="!snapshot.serviceCapabilities.assetManagement">启用台账需要历史存储、监测状态文件和操作员配置。当前可先查看传感器或排查端口。</p>
    <p v-else>先接入传感器，再创建电机，填写测点位置并登记运行工况。</p>
    <div v-if="!connectionError && snapshot.sensors.length" class="setup-ports">
      <RouterLink v-for="s in snapshot.sensors" :key="s.id" class="btn btn-secondary"
        :to="{name: 'sensor-workbench', params:{id:s.id}, query:{tab:'signals'}}">
        {{ s.port }} · {{ s.online ? '在线' : '离线' }}
      </RouterLink>
    </div>
    <div class="row">
      <RouterLink class="btn btn-primary" to="/sensors">查看端口与传感器<span v-if="!connectionError">（{{ onlineSensorsCount }}/{{ snapshot.sensors.length }} 在线）</span></RouterLink>
      <RouterLink v-if="snapshot.serviceCapabilities.assetManagement" class="btn btn-secondary" to="/machines?create=1"><Plus :size="18" />新增电机</RouterLink>
    </div>
  </section>
  <section v-else class="fleet">
    <div class="fleet-summary" role="group" aria-label="按电机状态筛选">
      <button v-for="(label, key) in motorLabels" :key="key" type="button"
        :aria-pressed="filter === key" :data-tone="key" @click="filter = key">
        <span>{{ label }}</span>
        <b>{{ key === 'all' ? cards.length : cards.filter(c => c.status === key).length }}</b>
      </button>
    </div>
    <div v-if="!visible.length" class="card empty-state">
      暂无符合条件的电机
      <button class="btn btn-secondary" @click="filter = 'all'">查看全部</button>
    </div>
    <div class="motor-grid">
      <article v-for="c in visible" :key="c.machine.id" :data-tone="c.status" class="equipment motor">
        <header>
          <h2>{{ c.machine.name }}</h2>
          <span class="state-label">{{ motorLabels[c.status] }}</span>
        </header>
        <div class="motor-meta">
          <span v-if="c.machine.location">{{ c.machine.location }}</span>
          <span>{{ c.work ? WORK_KIND_LABELS[c.work.kind] : '未登记工况' }}</span>
          <span v-if="c.work?.loadPercent != null">负载 {{ c.work.loadPercent }}%</span>
          <span>{{ c.sensors.length }} 个测点</span>
          <span v-if="c.alarm && c.missing && c.reading" class="text-warn">{{ c.reason }}</span>
        </div>
        <div v-if="c.reading" class="motor-measure">
          <div class="measure-line">
            <strong>{{ c.reading.value.toFixed(2) }} <small>mm/s</small></strong>
            <span>{{ c.reading.sensor.point }} · {{ metricLabel(c.reading.ev.channel) }}</span>
          </div>
          <div class="zone-scale" :style="c.reading.scale" aria-hidden="true"></div>
          <div class="measure-line">
            <b>{{ c.reading.ev.zone }} 区 · 振动速度 RMS</b>
            <span>B / C 分界 {{ c.reading.ev.boundariesMmS[1] }} mm/s</span>
          </div>
        </div>
        <div v-else class="motor-explanation">
          <strong>{{ c.reason || c.alarm?.title }}</strong>
          <span v-if="connectionError">重新连接后更新评估</span>
          <span v-else-if="c.missing">检查测点 {{ c.missing.name }}，数据恢复后再评估</span>
          <span v-else-if="c.status === 'stopped'">按工况登记暂停振动评估</span>
          <span v-else>请核对测点位置、安装验证和稳态工况</span>
        </div>
        <footer>
          <RouterLink v-if="c.alarm && !connectionError" to="/events">{{ c.alarm.title }}</RouterLink>
          <RouterLink v-else-if="c.missing && !connectionError" :to="{path:'/sensors', query:{port:c.missing.port}}">
            {{ c.reading ? c.reason : '排查端口' }}
          </RouterLink>
          <RouterLink v-else-if="c.reading" :to="{ name: 'sensor-workbench', params: { id:c.reading.sensor.id }, query: { tab:'signals' }}">
            <Waves :size="17" />查看波形
          </RouterLink>
          <span v-else>{{ connectionError ? '无法同步' : c.sensors.length ? '测点在线 ' + c.sensors.length : '等待绑定' }}</span>
          <RouterLink :to="{path:'/machines',query:{id:c.machine.id}}">查看电机<ChevronRight :size="17" /></RouterLink>
        </footer>
      </article>
    </div>
    <p class="console-hint">色带依次表示 A、B、C、D 振动区，标记指向分区最严重的测点读数。停机状态来自工况登记。</p>
  </section>
</template>
