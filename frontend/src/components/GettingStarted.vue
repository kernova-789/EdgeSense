<script setup lang="ts">
import { computed, ref } from "vue";
import { canMonitor } from "../domain";
import { store, isMock } from "../store";
const selected = ref("");
const data = computed(() => store.data!);
const sensor = computed(
  () =>
    data.value.sensors.find((s) => s.id === selected.value) ??
    data.value.sensors.find((s) => s.type) ??
    data.value.sensors[0],
);
const config = computed(() =>
  sensor.value
    ? `/sensors/${encodeURIComponent(sensor.value.id)}?tab=config`
    : "/sensors",
);
const steps = computed(() => [
  {
    label: "创建机器",
    done: !!data.value.machines.length,
    to: "/machines",
    hint: "为设备设置名称与位置",
  },
  {
    label: "选择接口与型号",
    done: !!sensor.value?.type,
    to: config.value,
    hint: "指定实际连接的传感器型号",
  },
  {
    label: "关联测点",
    done: !!sensor.value?.machineId && !!sensor.value.point,
    to: config.value,
    hint: "关联机器并填写测点名称",
  },
  {
    label: isMock ? "模拟测试连接" : "测试连接",
    done:
      !!sensor.value &&
      store.connectionChecks[sensor.value.id] === (sensor.value.revision ?? ""),
    to: config.value,
    hint: "在接口设置中点击测试连接；不等同于保存配置",
  },
  {
    label: "查看数据",
    done: !!sensor.value && !!(sensor.value.rawAt || sensor.value.featureAt),
    to: sensor.value ? `/sensors/${sensor.value.id}?tab=signals` : "/sensors",
    hint: "检查批次、单位与更新年龄",
  },
  {
    label: "选择模型或开始学习",
    done: !!sensor.value && canMonitor(sensor.value),
    to: sensor.value ? `/diagnostics?sensor=${sensor.value.id}` : "/learning",
    hint: "可先用兼容的通用模型，或学习正常工况",
  },
  {
    label: "启用监测",
    done: !!sensor.value?.monitoring,
    to: sensor.value
      ? `/diagnostics?sensor=${sensor.value.id}`
      : "/diagnostics",
    hint: "启用后仍需等待有效诊断结果",
  },
]);
</script>
<template>
  <details
    class="glass getting-started"
    :open="!data.machines.length || !data.sensors.some((s) => s.type)"
  >
    <summary>
      开始使用
      <span class="muted small"
        >{{ steps.filter((s) => s.done).length }} / 7 项就绪</span
      >
    </summary>
    <label v-if="data.sensors.length"
      >安装对象<select v-model="selected" aria-label="安装清单对象">
        <option value="">自动选择</option>
        <option v-for="s in data.sensors" :key="s.id" :value="s.id">
          {{ s.port }} · {{ s.name }}
        </option>
      </select></label
    >
    <ol class="setup-checklist">
      <li v-for="(step, i) in steps" :key="step.label">
        <RouterLink :to="step.to"
          ><b>{{ step.done ? "✓" : i + 1 }}</b
          ><span
            >{{ step.label }}<small>{{ step.hint }}</small></span
          ><span>{{ step.done ? "已就绪" : "前往" }} →</span></RouterLink
        >
      </li>
    </ol>
    <p class="small muted">
      清单用于串联操作；连接测试结果仅保留本页面会话。模拟验证不能替代真实硬件验收。
    </p>
  </details>
</template>
