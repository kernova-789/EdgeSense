<script setup lang="ts">
import { computed, reactive, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import { Plus, Search, Waves, Cable } from "lucide-vue-next";
import ModalDialog from "../components/ModalDialog.vue";
import { applySnapshot, connectionError, isMockMode, snapshot } from "../store/appStore";
import { BAUD_RATES, type SensorModel } from "../telemetry/iio";
import { demoPorts, connectDemoPort, testDemoPort } from "../api/mock";
import { formatNumber } from "../utils/format";

const router = useRouter();
const route = useRoute();
const filter = ref("全部");
const query = ref("");
watch(() => route.query.port, port => { query.value = typeof port === "string" ? port : ""; }, { immediate: true });

const ports = computed(() => {
  const sensors = snapshot.value?.sensors ?? [];
  // A physical port may have more than one configured device. Preserve each service entry.
  const entries = isMockMode
    ? demoPorts.map(port => ({ port, sensor: sensors.find(s => s.port === port) }))
    : sensors.map(sensor => ({ port: sensor.port, sensor }));
  return entries.map(({ port, sensor }) => ({
    port, sensor, machine: snapshot.value?.machines.find(m => m.id === sensor?.machineId),
    state: !sensor ? "空闲" : connectionError.value ? "未知" : sensor.online ? "在线" : "离线",
  }));
});
const filters = computed(() => ["全部", ...(connectionError.value ? ["未知"] : ["在线", "离线"]), ...(isMockMode ? ["空闲"] : [])]);
watch(filters, tabs => { if (!tabs.includes(filter.value)) filter.value = "全部"; });
const visible = computed(() => ports.value.filter(({port, sensor, machine, state}) =>
  (filter.value === "全部" || filter.value === state) &&
  [port, sensor?.name, sensor?.point, sensor?.id, sensor?.model, machine?.name]
    .some(value => value?.toLowerCase().includes(query.value.trim().toLowerCase()))));

function openSensor(id: string, tab: string) {
  router.push({ name: "sensor-workbench", params: { id }, query: { tab } });
}

const form = reactive({ port: "", model: "xyzs" as SensorModel, baud: 128000, parity: "none", stopBits: 1, name: "" });
const checked = ref(false);
const error = ref("");
watch(form, () => { checked.value = false; error.value = ""; }, { flush: "sync" });

function setup(port: string) {
  Object.assign(form, { port, model: "xyzs", baud: 128000, parity: "none", stopBits: 1, name: "" });
}

function checkOrConnect() {
  if (!isMockMode) return;
  const { port, model, baud, parity, stopBits, name } = form;
  try {
    if (!checked.value) {
      testDemoPort(port, model, baud, parity, stopBits);
      checked.value = true;
      return;
    }
    applySnapshot(connectDemoPort(port, model, baud, parity, stopBits, name.trim()));
    filter.value = "全部";
    query.value = port;
    form.port = "";
  } catch (err) {
    checked.value = false;
    error.value = err instanceof Error ? err.message : "连接失败";
  }
}
</script>

<template>
  <section class="fleet">
    <div class="port-toolbar">
      <div class="fleet-summary" role="group" aria-label="按端口状态筛选">
        <button v-for="item in filters" :key="item" :aria-pressed="filter === item" @click="filter = item">
          {{ item }} <b>{{ item === "全部" ? ports.length : ports.filter(p => p.state === item).length }}</b>
        </button>
      </div>
      <label class="port-search"><Search :size="18" /><input type="search" v-model="query" placeholder="搜索端口、电机或测点" aria-label="搜索端口、电机或测点" /></label>
    </div>
    <div v-if="!visible.length" class="card empty-state">
      {{ !snapshot ? "等待传感器列表" : !ports.length ? "服务未返回已配置的传感器" : "没有匹配的端口" }}
      <button v-if="ports.length" class="btn btn-secondary" @click="query = ''; filter = '全部'">清除筛选</button>
    </div>
    <div class="port-grid">
      <article v-for="{port, sensor, machine, state} in visible" :key="sensor?.id ?? port"
        class="equipment port" :class="{ idle: !sensor }" :data-tone="state === '在线' ? 'normal' : state === '离线' ? 'warning' : 'unknown'">
        <header>
          <h2>{{ port }}</h2><span class="state-label">{{ state }}</span>
        </header>
        <template v-if="sensor">
          <div class="port-info">
            <strong>{{ sensor.name }}</strong>
            <span>{{ machine ? [machine.name, sensor.point].filter(Boolean).join(' · ') : '未绑定电机' }}</span>
            <span>{{ sensor.model.toUpperCase() }} · {{ sensor.baudRate ? sensor.baudRate + ' bps' : '波特率未知' }}</span>
            <span v-if="state === '在线' && sensor.featureFresh">
              {{ formatNumber(sensor.velocityRmsMax) }} mm/s · {{ formatNumber(sensor.temperatureC, 1) }} °C
            </span>
            <span v-else>{{ state === '未知' ? '连接中断' : sensor.error?.message || '等待有效特征数据' }}</span>
          </div>
          <footer>
            <RouterLink v-if="!sensor.machineId && snapshot?.serviceCapabilities.assetManagement"
              :to="{path:'/machines',query:{bind:sensor.id}}">绑定电机</RouterLink>
            <button v-else-if="state === '在线'" @click="openSensor(sensor.id, 'config')">设备配置</button>
            <button v-else @click="openSensor(sensor.id,'history')">历史回放</button>
            <button class="port-open" @click="openSensor(sensor.id,'signals')">
              <Waves :size="16" />{{ state === '在线' ? '波形' : '诊断' }}
            </button>
          </footer>
        </template>
        <template v-else>
          <div class="port-info"><Cable :size="26" />未配置传感器</div>
          <footer><button :aria-label="port + ' 接入传感器'" @click="setup(port)"><Plus :size="18" />接入传感器</button></footer>
        </template>
      </article>
    </div>
    <p class="console-hint">{{ isMockMode ? "演示接入只在本次页面会话中生效，刷新后重置。" : "仅显示服务已配置的传感器。物理端口和串口参数由开发板配置。" }}</p>

    <ModalDialog v-if="isMockMode" :open="!!form.port" :title="form.port + ' · 接入传感器'" @close="form.port = ''">
      <div class="port-form">
        <p class="banner banner-info">模拟设备为 {{ form.port === 'RS485-8' ? 'XYZ' : 'XYZS' }}，128000 bps，8N1。测试不会访问串口。</p>
        <label>测点名称（选填）<input v-model="form.name" placeholder="例如 2 号电机驱动端" maxlength="64" /></label>
        <label>传感器型号<select v-model="form.model"><option value="xyzs">XYZS · 温振声</option><option value="xyz">XYZ · 温振</option></select></label>
        <label>波特率<select v-model.number="form.baud"><option v-for="baud in BAUD_RATES" :key="baud" :value="baud">{{ baud }}</option></select></label>
        <label>奇偶校验<select v-model="form.parity"><option value="none">无校验</option><option value="even">偶校验</option><option value="odd">奇校验</option></select></label>
        <label>停止位<select v-model.number="form.stopBits"><option>1</option><option>2</option></select></label>
        <p v-if="error" role="alert" class="banner banner-danger">{{ error }}</p>
        <p v-if="checked" role="status" class="banner banner-ok">模拟连接成功，可以保存。</p>
      </div>
      <template #footer>
        <button class="btn btn-secondary" @click="form.port = ''">取消</button>
        <button class="btn btn-primary" @click="checkOrConnect">{{ checked ? "保存接入" : "测试连接" }}</button>
      </template>
    </ModalDialog>
  </section>
</template>
