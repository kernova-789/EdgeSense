<script setup lang="ts">
import { computed, onMounted, reactive, ref } from "vue";
import { useRouter } from "vue-router";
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
const selectedMachineId = ref<string>("");

// Machine modal
const machineModalOpen = ref(false);
const machineForm = reactive({
  id: "",
  name: "",
  kind: "",
  location: "",
  ratedPowerKw: 75,
  ratedRpm: 1480,
});

// Binding modal
const bindingModalOpen = ref(false);
const bindingForm = reactive({
  sensorId: "",
  machineId: "",
  point: "",
  nonRotating: true,
  verification: "",
});

// Work condition modal
const workModalOpen = ref(false);
const workForm = reactive<{
  machineId: string;
  kind: WorkKind;
  rpm: number;
  loadPercent: number | undefined;
  note: string;
}>({
  machineId: "",
  kind: "steady",
  rpm: 1480,
  loadPercent: 80,
  note: "",
});

const machines = computed(
  () => monitoringState.value?.machines ?? snapshot.value?.machines ?? [],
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
  return sensors.value.filter((s) => bindings.value[s.id]?.machineId === m.id || s.machineId === m.id);
});

const machineWork = computed(() => {
  const m = activeMachine.value;
  if (!m) return [];
  return workList.value.filter((w) => w.machineId === m.id);
});

const machineEvaluations = computed(() => {
  const evals = monitoringState.value?.evaluations ?? {};
  return machineSensors.value.flatMap((s) =>
    (evals[s.id] ?? s.vibrationEvaluations ?? []).map((ev) => ({ sensor: s, ev })),
  );
});

const unboundSensors = computed(() =>
  sensors.value.filter((s) => !bindings.value[s.id]?.machineId && !s.machineId),
);

function openCreateMachine() {
  Object.assign(machineForm, {
    id: "",
    name: "",
    kind: "三相异步电动机",
    location: "",
    ratedPowerKw: 75,
    ratedRpm: 1480,
  });
  machineModalOpen.value = true;
}

function openEditMachine(m: Machine) {
  Object.assign(machineForm, {
    id: m.id,
    name: m.name,
    kind: m.kind,
    location: m.location || "",
    ratedPowerKw: m.ratedPowerKw ?? 0,
    ratedRpm: m.ratedRpm ?? 0,
  });
  machineModalOpen.value = true;
}

async function submitMachine() {
  if (!machineForm.name.trim() || !machineForm.kind.trim()) {
    notify("请填写机器名称和设备类型", "warn");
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
    applySnapshot(next);
    await refreshSystemStatus();
    machineModalOpen.value = false;
    notify(`已保存机器资产：${machineForm.name}`, "ok");
  } catch (err) {
    handleWriteError(err, "保存机器失败");
  } finally {
    busy.value = false;
  }
}

function openBindSensor(sensorId?: string) {
  const sid = sensorId || sensors.value[0]?.id || "";
  const existing = bindings.value[sid];
  Object.assign(bindingForm, {
    sensorId: sid,
    machineId: existing?.machineId || activeMachine.value?.id || machines.value[0]?.id || "",
    point: existing?.point || "驱动端轴承座",
    nonRotating: existing?.nonRotating ?? true,
    verification: existing?.verification || "",
  });
  bindingModalOpen.value = true;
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
    rpm: target.ratedRpm || 1480,
    loadPercent: 80,
    note: "",
  });
  workModalOpen.value = true;
}

async function submitWork() {
  if (!workForm.machineId) return;
  busy.value = true;
  try {
    const next = await apiClient.recordWork({
      machineId: workForm.machineId,
      kind: workForm.kind,
      ...(workForm.kind === "steady" ? { rpm: Number(workForm.rpm) } : {}),
      ...(workForm.loadPercent !== undefined && Number.isFinite(workForm.loadPercent)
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

onMounted(() => {
  void refreshSystemStatus();
});
</script>

<template>
  <div class="stack">
    <div v-if="!assetSupported" class="banner banner-info">
      <span>当前服务未启用监测与资产状态文件（<code>monitoring.stateFile</code>），资产台账功能不可用。</span>
    </div>

    <div class="row-between">
      <div class="row">
        <button type="button" class="btn btn-primary" :disabled="!assetSupported" @click="openCreateMachine">
          <Plus :size="15" />
          新增机器资产
        </button>
        <button
          type="button"
          class="btn btn-secondary"
          :disabled="!assetSupported || sensors.length === 0"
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

    <div v-if="assetSupported && unboundSensors.length" class="banner banner-warn">
      <span>
        当前有 <strong>{{ unboundSensors.length }}</strong> 只传感器尚未绑定到机器测点（{{
          unboundSensors.map((s) => `${s.name} [${s.port}]`).join("、")
        }}），绑定并登记稳态工况后即可启用国标烈度评估。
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
            <h3>机器台账（{{ machines.length }}）</h3>
            <p class="card-subtitle">选择机器查看测点、工况与振动评估</p>
          </div>
        </div>
        <div v-if="machines.length === 0" class="empty-state">
          尚未录入机器资产，请点击「新增机器资产」。
        </div>
        <div v-else class="machine-items">
          <button
            v-for="m in machines"
            :key="m.id"
            type="button"
            class="machine-item"
            :class="{ active: activeMachine?.id === m.id }"
            @click="selectedMachineId = m.id"
          >
            <div class="row-between">
              <strong>{{ m.name }}</strong>
              <span class="mono small muted">{{ m.ratedPowerKw || 0 }} kW</span>
            </div>
            <div class="small muted">
              {{ m.kind }} · {{ m.location || "未填写安装位置" }} · {{ m.ratedRpm || 0 }} RPM
            </div>
          </button>
        </div>
      </aside>

      <!-- Right: Machine Detail -->
      <section class="stack" style="min-width: 0">
        <div v-if="!activeMachine" class="card empty-state">
          <Factory :size="28" style="opacity: 0.45; margin-bottom: 6px" />
          <div>请选择或新建一台被监测机器设备。</div>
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
              <div class="row">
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
                <dd class="mono">{{ activeMachine.ratedPowerKw ?? 0 }} kW</dd>
              </div>
              <div>
                <dt>额定转速</dt>
                <dd class="mono">{{ activeMachine.ratedRpm ?? 0 }} RPM</dd>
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
            <div class="stack">
              <VibrationZoneCard
                v-for="(item, idx) in machineEvaluations"
                :key="`${item.sensor.id}-${item.ev.standard}-${idx}`"
                :evaluation="item.ev"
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
              <button type="button" class="btn btn-secondary btn-sm" @click="openBindSensor()">
                <Link2 :size="14" />
                配置绑定
              </button>
            </div>

            <div v-if="machineSensors.length === 0" class="empty-state">
              该机器尚未绑定任何传感器测点。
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
                    <td>{{ bindings[s.id]?.point || s.point || "—" }}</td>
                    <td>
                      <StatusBadge :tone="bindings[s.id]?.nonRotating ? 'ok' : 'warn'">
                        {{ bindings[s.id]?.nonRotating ? "是（符合标准）" : "否" }}
                      </StatusBadge>
                    </td>
                    <td>{{ bindings[s.id]?.verification || "尚未填写校验记录" }}</td>
                    <td>
                      <div class="row" style="gap: 6px">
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
                <p class="card-subtitle">登记稳态运行转速后，后端将自动激活该机器的振动国标分区评估</p>
              </div>
            </div>
            <div v-if="machineWork.length === 0" class="empty-state">
              暂无该机器的运行工况记录。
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
      :title="machineForm.id ? '编辑机器铭牌参数' : '新增被监测机器'"
      subtitle="额定功率与额定转速用于 GB/T 6075.3 机械分类评估"
      @close="machineModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>机器名称 *</label>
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
          保存机器
        </button>
      </template>
    </ModalDialog>

    <!-- Sensor Binding Modal -->
    <ModalDialog
      :open="bindingModalOpen"
      title="配置传感器测点绑定"
      subtitle="将物理传感器关联至具体机器与测点，并记录安装验证情况"
      @close="bindingModalOpen = false"
    >
      <div class="stack">
        <div class="field">
          <label>传感器</label>
          <select v-model="bindingForm.sensorId">
            <option v-for="s in sensors" :key="s.id" :value="s.id">
              {{ s.name }} ({{ s.id }} · {{ s.port }})
            </option>
          </select>
        </div>
        <div class="field">
          <label>目标机器（留空则解除绑定）</label>
          <select v-model="bindingForm.machineId">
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
      title="登记机器运行工况"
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
