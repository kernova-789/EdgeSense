<script setup lang="ts">
import { computed, onMounted, reactive, ref, watch } from "vue";
import { useRoute, useRouter } from "vue-router";
import {
  Factory,
  Plus,
  Link2,
  ClipboardList,
  Pencil,
  Unlink,
  RefreshCw,
} from "lucide-vue-next";
import StatusBadge from "../components/StatusBadge.vue";
import ModalDialog from "../components/ModalDialog.vue";
import VibrationZoneCard from "../components/VibrationZoneCard.vue";
import { apiClient } from "../api/client";
import type { Machine, SensorBinding, WorkKind } from "../api/types";
import {
  applySnapshot,
  handleWriteError,
  monitoringState,
  notify,
  refreshSystemStatus,
  snapshot,
} from "../store/appStore";
import { WORK_KIND_LABELS, formatTime } from "../utils/format";

const router = useRouter();
const busy = ref(false);
const route = useRoute();
const selectedMachineId = ref("");
const pendingBinding = ref("");

// Machine modal
const machineModalOpen = ref(false);
const machineForm = reactive({
  id: "",
  name: "",
  kind: "",
  location: "",
  ratedPowerKw: undefined as number | undefined,
  ratedRpm: undefined as number | undefined,
});

// Binding modal
const bindingModalOpen = ref(false);
const bindingForm = reactive({
  sensorId: "",
  machineId: "",
  point: "",
  nonRotating: false,
  verification: "",
});

// Work condition modal
const workModalOpen = ref(false);
const workForm = reactive<{
  machineId: string;
  kind: WorkKind;
  rpm: number | undefined;
  loadPercent: number | undefined;
  note: string;
}>({
  machineId: "",
  kind: "steady",
  rpm: undefined,
  loadPercent: undefined,
  note: "",
});

const machines = computed(
  () => snapshot.value?.machines ?? monitoringState.value?.machines ?? [],
);
const sensors = computed(() => snapshot.value?.sensors ?? []);
const bindings = computed(() => monitoringState.value?.bindings ?? {});
const workList = computed(() =>
  [...(monitoringState.value?.work ?? [])].reverse(),
);
const assetSupported = computed(
  () => Boolean(snapshot.value?.serviceCapabilities.assetManagement),
);

const activeMachine = computed(() => {
  if (!machines.value.length) return null;
  return (
    machines.value.find((m) => m.id === selectedMachineId.value) ??
    machines.value[0]!
  );
});

const machineSensors = computed(() => {
  const m = activeMachine.value;
  if (!m) return [];
  return sensors.value.filter((s) => s.machineId === m.id);
});

const machineWork = computed(() => {
  const m = activeMachine.value;
  if (!m) return [];
  return workList.value.filter((w) => w.machineId === m.id);
});

const machineEvaluations = computed(() => {
  return machineSensors.value.flatMap((s) =>
    s.vibrationEvaluations.map((ev) => ({ sensor: s, ev })),
  );
});

const unboundSensors = computed(() =>
  sensors.value.filter(s => !s.machineId),
);

function openCreateMachine() {
  Object.assign(machineForm, {
    id: "",
    name: "",
    kind: "",
    location: "",
    ratedPowerKw: undefined,
    ratedRpm: undefined,
  });
  machineModalOpen.value = true;
}

function openEditMachine(m: Machine) {
  Object.assign(machineForm, {
    id: m.id,
    name: m.name,
    kind: m.kind,
    location: m.location || "",
    ratedPowerKw: m.ratedPowerKw || undefined,
    ratedRpm: m.ratedRpm || undefined,
  });
  machineModalOpen.value = true;
}

async function submitMachine() {
  if (!machineForm.name.trim() || !machineForm.kind.trim()) {
    notify("请填写电机名称和设备类型", "warn");
    return;
  }
  if (Number(machineForm.ratedPowerKw) < 0 || Number(machineForm.ratedRpm) < 0) {
    notify("额定值不能为负数", "warn");
    return;
  }
  busy.value = true;
  try {
    const next = await apiClient.saveMachine({
      ...(machineForm.id ? { id: machineForm.id } : {}),
      name: machineForm.name.trim(),
      kind: machineForm.kind.trim(),
      location: machineForm.location.trim(),
      ratedPowerKw: Number(machineForm.ratedPowerKw) || 0,
      ratedRpm: Number(machineForm.ratedRpm) || 0,
    });
    const saved = next.machines.find(m => m.id === machineForm.id || !machines.value.some(old => old.id === m.id));
    applySnapshot(next);
    if (saved) await router.replace({ path: "/machines", query: { id:saved.id } });
    await refreshSystemStatus();
    machineModalOpen.value = false;
    notify("已保存电机 " + machineForm.name, "ok");
    if (pendingBinding.value) openBindSensor(pendingBinding.value);
  } catch (err) {
    handleWriteError(err, "保存电机失败");
  } finally {
    busy.value = false;
  }
}

function openBindSensor(sensorId?: string) {
  const sid = sensorId || unboundSensors.value[0]?.id || sensors.value[0]?.id || "";
  const sensor = sensors.value.find(s => s.id === sid);
  const previous = bindings.value[sid];
  const existing = previous?.machineId === sensor?.machineId ? previous : undefined;
  Object.assign(bindingForm, {
    sensorId: sid,
    machineId: sensor?.machineId || activeMachine.value?.id || "",
    point: sensor?.point || "",
    nonRotating: existing?.nonRotating ?? false,
    verification: existing?.verification || "",
  });
  bindingModalOpen.value = true;
}

function resetInstallation() {
  bindingForm.point = "";
  bindingForm.nonRotating = false;
  bindingForm.verification = "";
}

async function submitBinding() {
  if (!bindingForm.sensorId) return;
  if (bindingForm.machineId && !bindingForm.point.trim()) {
    notify("绑定测点时请填写具体安装测点位置", "warn");
    return;
  }
  busy.value = true;
  try {
    const payload: SensorBinding = {
      sensorId: bindingForm.sensorId,
      machineId: bindingForm.machineId,
      point: bindingForm.point.trim(),
      nonRotating: bindingForm.nonRotating,
      verification: bindingForm.verification.trim(),
    };
    const next = await apiClient.saveBinding(payload);
    applySnapshot(next);
    if (payload.machineId) await router.replace({ path: "/machines", query: { id:payload.machineId } });
    await refreshSystemStatus();
    bindingModalOpen.value = false;
    notify(bindingForm.machineId ? "测点绑定已更新" : "已解除该传感器绑定", "ok");
  } catch (err) {
    handleWriteError(err, "更新测点绑定失败");
  } finally {
    busy.value = false;
  }
}

async function unbindSensor(sensorId: string) {
  busy.value = true;
  try {
    const next = await apiClient.saveBinding({
      sensorId,
      machineId: "",
      point: "",
      nonRotating: false,
      verification: "",
    });
    applySnapshot(next);
    await refreshSystemStatus();
    notify(`已解除 ${sensorId} 的测点绑定`, "info");
  } catch (err) {
    handleWriteError(err, "解绑失败");
  } finally {
    busy.value = false;
  }
}

function openRecordWork(machine?: Machine) {
  const target = machine ?? activeMachine.value;
  if (!target) return;
  Object.assign(workForm, {
    machineId: target.id,
    kind: "steady" as WorkKind,
    rpm: undefined,
    loadPercent: undefined,
    note: "",
  });
  workModalOpen.value = true;
}

async function submitWork() {
  if (!workForm.machineId) return;
  if (workForm.kind === "steady") {
    const { rpm, loadPercent } = workForm;
    if (!rpm || rpm < 1 || rpm > 100000 || (loadPercent != null && (loadPercent < 0 || loadPercent > 200))) {
      notify("请填写实际转速（1–100000 RPM），负载率可留空或填写 0–200%", "warn");
      return;
    }
  }
  busy.value = true;
  try {
    const next = await apiClient.recordWork({
      machineId: workForm.machineId,
      kind: workForm.kind,
      ...(workForm.kind === "steady" ? { rpm: Number(workForm.rpm) } : {}),
      ...(workForm.kind === "steady" && workForm.loadPercent !== undefined && Number.isFinite(workForm.loadPercent)
        ? { loadPercent: Number(workForm.loadPercent) }
        : {}),
      note: workForm.note.trim(),
    });
    applySnapshot(next);
    await refreshSystemStatus();
    workModalOpen.value = false;
    notify("运行工况记录已提交并生效", "ok");
  } catch (err) {
    handleWriteError(err, "登记工况失败");
  } finally {
    busy.value = false;
  }
}

watch(() => route.query.id, id => {
  if (typeof id === "string") selectedMachineId.value = id;
}, { immediate: true });

watch([() => route.query, assetSupported, sensors], ([query, supported, list]) => {
  if (!supported) return;
  const sid = typeof query.bind === "string" ? query.bind : "";
  if (sid && list.some(s => s.id === sid)) {
    if (machines.value.length) openBindSensor(sid);
    else {
      pendingBinding.value = sid;
      openCreateMachine();
    }
  } else if (query.create === "1") openCreateMachine();
  else return;
  void router.replace({ path: "/machines" });
}, { immediate: true });

watch(machineModalOpen, open => { if (!open) pendingBinding.value = ""; });
onMounted(() => { void refreshSystemStatus(); });
</script>

<template>
  <div class="stack">
    <div v-if="!assetSupported" class="banner banner-info">
      <span>当前服务未启用电机台账。请检查历史存储、<code>monitoring.stateFile</code> 与 <code>monitoring.operators</code> 配置。</span>
    </div>

    <div class="row-between">
      <div class="row">
        <button type="button" class="btn btn-primary" :disabled="!assetSupported" @click="openCreateMachine">
          <Plus :size="15" />
          新增电机
        </button>
        <button
          type="button"
          class="btn btn-secondary"
          :disabled="!assetSupported || !machines.length || !sensors.length"
          @click="openBindSensor()"
        >
          <Link2 :size="15" />
          绑定传感器测点
        </button>
      </div>
      <button type="button" class="btn btn-secondary btn-sm" @click="refreshSystemStatus(false)">
        <RefreshCw :size="14" />
        刷新监测状态
      </button>
    </div>

    <div v-if="assetSupported && machines.length && unboundSensors.length" class="banner banner-warn">
      <span>
        当前有 <strong>{{ unboundSensors.length }}</strong> 只传感器尚未绑定到电机测点（{{
          unboundSensors.map((s) => `${s.name} [${s.port}]`).join("、")
        }}），请登记测点与安装验证信息。
      </span>
      <button
        type="button"
        class="btn btn-secondary btn-sm"
        style="margin-left: auto"
        @click="openBindSensor(unboundSensors[0]!.id)"
      >
        立即绑定
      </button>
    </div>

    <!-- Master-Detail Layout -->
    <div class="machines-layout">
      <!-- Left: Machines List -->
      <aside class="card machine-list-card">
        <div class="card-header">
          <div>
            <h3>电机台账（{{ machines.length }}）</h3>
            <p class="card-subtitle">选择电机查看测点、工况与振动评估</p>
          </div>
        </div>
        <div v-if="machines.length === 0" class="empty-state">
          {{ assetSupported ? "点击「新增电机」开始登记。" : "台账未启用" }}
        </div>
        <div v-else class="machine-items">
          <button
            v-for="m in machines"
            :key="m.id"
            type="button"
            class="machine-item"
            :class="{ active: activeMachine?.id === m.id }"
            @click="router.replace({path:'/machines', query:{id:m.id}})"
          >
            <div class="row-between">
              <strong>{{ m.name }}</strong>
              <span class="mono small muted">{{ m.ratedPowerKw || "—" }} kW</span>
            </div>
            <div class="small muted">
              {{ m.kind }} · {{ m.location || "未填写安装位置" }} · {{ m.ratedRpm || "—" }} RPM
            </div>
          </button>
        </div>
      </aside>

      <!-- Right: Machine Detail -->
      <section class="stack" style="min-width: 0">
        <div v-if="!activeMachine" class="card empty-state">
          <Factory :size="28" style="opacity: 0.45; margin-bottom: 6px" />
          <div>{{ assetSupported ? "请选择或新增电机" : "可从端口与传感器查看测点数据" }}</div>
        </div>

        <template v-else>
          <!-- Machine Header -->
          <div class="card">
            <div class="row-between">
              <div>
                <h2 style="margin: 0; font-size: 1.15rem">{{ activeMachine.name }}</h2>
                <p class="card-subtitle">
                  ID <code>{{ activeMachine.id }}</code> · {{ activeMachine.kind }} ·
                  {{ activeMachine.location || "位置未填" }}
                </p>
              </div>
              <div class="row" v-if="assetSupported">
                <button type="button" class="btn btn-secondary btn-sm" @click="openEditMachine(activeMachine)">
                  <Pencil :size="14" />
                  编辑铭牌
                </button>
                <button type="button" class="btn btn-primary btn-sm" @click="openRecordWork(activeMachine)">
                  <ClipboardList :size="14" />
                  登记当前工况
                </button>
              </div>
            </div>

            <dl class="kv-grid" style="margin-top: 14px">
              <div>
                <dt>额定功率</dt>
                <dd class="mono">{{ activeMachine.ratedPowerKw || "—" }} kW</dd>
              </div>
              <div>
                <dt>额定转速</dt>
                <dd class="mono">{{ activeMachine.ratedRpm || "—" }} RPM</dd>
              </div>
              <div>
                <dt>已绑传感器</dt>
                <dd class="mono">{{ machineSensors.length }} 只</dd>
              </div>
              <div>
                <dt>最新登记工况</dt>
                <dd>
                  <template v-if="machineWork[0]">
                    {{ WORK_KIND_LABELS[machineWork[0].kind] || machineWork[0].kind }}
                    <span v-if="machineWork[0].rpm > 0" class="mono">({{ machineWork[0].rpm }} RPM)</span>
                  </template>
                  <template v-else>尚未登记</template>
                </dd>
              </div>
            </dl>
          </div>

          <!-- Vibration Evaluations for this Machine -->
          <div v-if="machineEvaluations.length" class="card">
            <div class="card-header">
              <div>
                <h3>国标振动烈度评估（GB/T 6075.3 / GB/T 41850.1）</h3>
                <p class="card-subtitle">依赖额定功率/转速、非旋转部件安装校验及有效稳态运行工况</p>
              </div>
            </div>
            <div class="evaluation-grid">
              <VibrationZoneCard
                v-for="(item, idx) in machineEvaluations"
                :key="`${item.sensor.id}-${item.ev.standard}-${idx}`"
                :evaluation="item.ev"
                :point="[item.sensor.port, item.sensor.point || item.sensor.name].join(' · ')"
              />
            </div>
          </div>

          <!-- Bound Sensors -->
          <div class="card">
            <div class="card-header">
              <div>
                <h3>已绑定测点传感器</h3>
                <p class="card-subtitle">测点安装校验记录将在更换传感器工况后自动清零，提示重新校验</p>
              </div>
              <button type="button" class="btn btn-secondary btn-sm" :disabled="!assetSupported || !sensors.length" @click="openBindSensor()">
                <Link2 :size="14" />
                配置绑定
              </button>
            </div>

            <div v-if="machineSensors.length === 0" class="empty-state">
              该电机尚未绑定任何传感器测点。
            </div>
            <div v-else class="table-wrap">
              <table class="data-table">
                <thead>
                  <tr>
                    <th>传感器</th>
                    <th>安装测点</th>
                    <th>非旋转部件</th>
                    <th>安装校验备注</th>
                    <th>操作</th>
                  </tr>
                </thead>
                <tbody>
                  <tr v-for="s in machineSensors" :key="s.id">
                    <td>
                      <a href="" @click.prevent="router.push(`/sensors/${s.id}`)">
                        <strong>{{ s.name }}</strong>
                      </a>
                      <div class="mono small muted">{{ s.id }} · {{ s.port }}</div>
                    </td>
                    <td>{{ s.point || "—" }}</td>
                    <td>
                      <StatusBadge :tone="bindings[s.id]?.nonRotating ? 'ok' : 'warn'">
                        {{ bindings[s.id]?.nonRotating ? "是" : "否" }}
                      </StatusBadge>
                    </td>
                    <td>{{ bindings[s.id]?.verification || "尚未填写校验记录" }}</td>
                    <td>
                      <div v-if="assetSupported" class="row" style="gap: 6px">
                        <button type="button" class="btn btn-secondary btn-sm" @click="openBindSensor(s.id)">
                          编辑
                        </button>
                        <button
                          type="button"
                          class="btn btn-danger-ghost btn-sm"
                          :disabled="busy"
                          @click="unbindSensor(s.id)"
                        >
                          <Unlink :size="13" />
                          解绑
                        </button>
                      </div>
                    </td>
                  </tr>
                </tbody>
              </table>
            </div>
          </div>

          <!-- Work Condition History -->
          <div class="card">
            <div class="card-header">
              <div>
                <h3>运行工况登记流水（{{ machineWork.length }}）</h3>
                <p class="card-subtitle">登记稳态运行转速后，后端将自动激活该电机的振动国标分区评估</p>
              </div>
            </div>
            <div v-if="machineWork.length === 0" class="empty-state">
              暂无该电机的运行工况记录。
            </div>
            <div v-else class="table-wrap">
              <table class="data-table">
                <thead>
                  <tr>
                    <th>登记时间</th>
                    <th>工况类型</th>
                    <th>转速 / 负载</th>
                    <th>备注</th>
                    <th>操作员</th>
                  </tr>
                </thead>
                <tbody>
                  <tr v-for="w in machineWork.slice(0, 30)" :key="w.id">
                    <td class="mono">{{ formatTime(w.at, true) }}</td>
                    <td>
                      <StatusBadge :tone="w.kind === 'steady' ? 'ok' : w.kind === 'stop' ? 'neutral' : 'info'">
                        {{ WORK_KIND_LABELS[w.kind] || w.kind }}
                      </StatusBadge>
                    </td>
                    <td class="mono">
                      {{ w.rpm > 0 ? `${w.rpm} RPM` : "—" }}
                      <span v-if="w.loadPercent !== undefined"> · {{ w.loadPercent }}%</span>
                    </td>
                    <td>{{ w.note || "—" }}</td>
                    <td class="mono">{{ w.actor }}</td>
                  </tr>
                </tbody>
              </table>
            </div>
          </div>
        </template>
      </section>
    </div>

    <!-- Create / Edit Machine Modal -->
    <ModalDialog
      :open="machineModalOpen"
      :title="machineForm.id ? '编辑电机铭牌参数' : '新增电机'"
      subtitle="额定功率与额定转速用于 GB/T 6075.3 机械分类评估"
      @close="machineModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>电机名称 *</label>
          <input v-model="machineForm.name" type="text" placeholder="例如：1# 离心风机主电机" />
        </div>
        <div class="grid grid-2">
          <div class="field">
            <label>设备类型 *</label>
            <input v-model="machineForm.kind" type="text" placeholder="例如：三相异步电动机" />
          </div>
          <div class="field">
            <label>安装位置</label>
            <input v-model="machineForm.location" type="text" placeholder="例如：一号车间泵房" />
          </div>
        </div>
        <div class="grid grid-2">
          <div class="field">
            <label>额定功率 (kW)</label>
            <input v-model.number="machineForm.ratedPowerKw" type="number" min="0" step="0.1" class="mono" />
          </div>
          <div class="field">
            <label>额定转速 (RPM)</label>
            <input v-model.number="machineForm.ratedRpm" type="number" min="0" step="1" class="mono" />
          </div>
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="machineModalOpen = false">取消</button>
        <button type="button" class="btn btn-primary" :disabled="busy" @click="submitMachine">
          保存电机
        </button>
      </template>
    </ModalDialog>

    <!-- Sensor Binding Modal -->
    <ModalDialog
      :open="bindingModalOpen"
      title="配置传感器测点绑定"
      subtitle="将物理传感器关联至具体电机与测点，并记录安装验证情况"
      @close="bindingModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>传感器</label>
          <select :value="bindingForm.sensorId" @change="openBindSensor(($event.target as HTMLSelectElement).value)">
            <option v-for="s in sensors" :key="s.id" :value="s.id">
              {{ s.name }} ({{ s.id }} · {{ s.port }})
            </option>
          </select>
        </div>
        <div class="field">
          <label>目标电机（留空则解除绑定）</label>
          <select v-model="bindingForm.machineId" @change="resetInstallation">
            <option value="">（解除绑定）</option>
            <option v-for="m in machines" :key="m.id" :value="m.id">
              {{ m.name }} ({{ m.id }})
            </option>
          </select>
        </div>
        <template v-if="bindingForm.machineId">
          <div class="field">
            <label>测点位置 *</label>
            <input v-model="bindingForm.point" type="text" placeholder="例如：驱动端水平轴承座" />
          </div>
          <label class="row" style="cursor: pointer">
            <input v-model="bindingForm.nonRotating" type="checkbox" style="width: auto" />
            <span>安装于非旋转部件表面（GB/T 6075.3 要求）</span>
          </label>
          <div class="field">
            <label>安装紧固与校准核验记录</label>
            <input
              v-model="bindingForm.verification"
              type="text"
              placeholder="例如：螺柱紧固安装，方向对准合格"
            />
          </div>
        </template>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="bindingModalOpen = false">取消</button>
        <button type="button" class="btn btn-primary" :disabled="busy" @click="submitBinding">
          保存绑定
        </button>
      </template>
    </ModalDialog>

    <!-- Record Work Condition Modal -->
    <ModalDialog
      :open="workModalOpen"
      title="登记电机运行工况"
      subtitle="稳态运行（steady）需提供当前实际运行转速（RPM）"
      @close="workModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>工况类型</label>
          <select v-model="workForm.kind">
            <option v-for="(label, k) in WORK_KIND_LABELS" :key="k" :value="k">
              {{ label }} ({{ k }})
            </option>
          </select>
        </div>
        <div v-if="workForm.kind === 'steady'" class="grid grid-2">
          <div class="field">
            <label>实际运行转速 (RPM) *</label>
            <input v-model.number="workForm.rpm" type="number" min="1" max="100000" class="mono" />
          </div>
          <div class="field">
            <label>当前负载率 (%)</label>
            <input v-model.number="workForm.loadPercent" type="number" min="0" max="200" class="mono" />
          </div>
        </div>
        <div class="field">
          <label>工况说明 / 巡检备注</label>
          <textarea v-model="workForm.note" rows="3" placeholder="记录工况切换原因、负荷变化或维护详情…" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="btn btn-secondary" @click="workModalOpen = false">取消</button>
        <button type="button" class="btn btn-primary" :disabled="busy" @click="submitWork">
          提交工况
        </button>
      </template>
    </ModalDialog>
  </div>
</template>

<style scoped>
.evaluation-grid {
  display: grid;
  gap: 12px;
  grid-template-columns: repeat(auto-fit, minmax(min(100%, 375px), 1fr));
}
.machines-layout {
  display: grid;
  grid-template-columns: 310px minmax(0, 1fr);
  gap: 16px;
  align-items: start;
}
@media (max-width: 900px) {
  .machines-layout {
    grid-template-columns: 1fr;
  }
}
.machine-items {
  display: flex;
  flex-direction: column;
  gap: 8px;
}
.machine-item {
  width: 100%;
  text-align: left;
  padding: 12px 13px;
  border-radius: var(--radius-md);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  color: var(--text);
  cursor: pointer;
  display: flex;
  flex-direction: column;
  gap: 4px;
}
.machine-item:hover {
  background: var(--bg-hover);
  border-color: var(--border-strong);
}
.machine-item.active {
  background: var(--accent-soft);
  border-color: var(--accent);
}
</style>
