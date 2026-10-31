<script setup lang="ts">
import { computed, reactive, ref } from "vue";
import { vSelectionRail } from "../appearance/selectionRail";
import {
  Check,
  ChevronRight,
  LockKeyhole,
  SlidersHorizontal,
} from "lucide-vue-next";
import {
  getIioDefinitions,
  validateIioWrite,
  type IioDefinition,
} from "../telemetry/iio";
import type { SensorTelemetry } from "../telemetry/types";
import { capabilityReasonText, iioWriteReason } from "../capabilities";
import SoundStatusPanel from "./SoundStatusPanel.vue";
const props = defineProps<{
  telemetry: SensorTelemetry;
  busy: boolean;
  connected: boolean;
}>();
const emit = defineEmits<{
  apply: [definition: IioDefinition, value: string];
}>();
const category = ref("acquisition");
const drafts = reactive<Record<string, string>>({});
const validation = ref("");
const definitions = computed(() => getIioDefinitions(props.telemetry.model));
const categories = computed(() => [
  { id: "acquisition", label: "采集与轮询" },
  { id: "sensor", label: "传感器参数" },
  { id: "buffer", label: "缓冲与通道" },
  { id: "status", label: "状态与统计" },
  { id: "channels", label: "通道原始值" },
  ...(props.telemetry.model === "xyzs" ? [{ id: "sound", label: "声音状态" }] : []),
]);
function section(d: IioDefinition) {
  if (d.path.startsWith("buffer/") || d.path.startsWith("scan_elements/"))
    return "buffer";
  if (d.path.startsWith("in_")) return "channels";
  if (/^sensor_(acquisition|raw_duration|feature_duration|poll_)/.test(d.path))
    return "acquisition";
  if (
    /^sensor_(baudrate|sampling_|feature_enable|parameter_switch|firmware_version)/.test(
      d.path,
    )
  )
    return "sensor";
  return "status";
}
const displayed = computed(() =>
  definitions.value.filter((d) => section(d) === category.value),
);
function current(d: IioDefinition) {
  return props.telemetry.attributes[d.key]?.value ?? "";
}
function value(d: IioDefinition) {
  return drafts[d.key] ?? current(d);
}
function canWrite(d: IioDefinition) {
  return d.access !== "read" && d.path !== "sensor_firmware_update" && !writeReason(d);
}
function writeReason(d: IioDefinition) {
  return iioWriteReason(props.telemetry, d.key);
}
function apply(d: IioDefinition) {
  if (!canWrite(d)) {
    validation.value = writeReason(d) || "此属性暂不可写。";
    return;
  }
  const raw = value(d).trim();
  const values = Object.fromEntries(
    Object.entries(props.telemetry.attributes).map(([key, v]) => [
      key,
      v.value,
    ]),
  );
  const error = validateIioWrite(d, raw, values);
  validation.value = error || "";
  if (!error) emit("apply", d, raw);
}
function formatted(d: IioDefinition) {
  const raw = current(d);
  return d.options?.find((o) => o.value === raw)?.label || raw || "—";
}
</script>
<template>
  <section class="glass iio-panel" aria-label="IIO 实时配置">
    <div class="section-heading">
      <div>
        <span class="eyebrow">DRIVER CONTROL</span>
        <h2><SlidersHorizontal :size="19" /> IIO 实时配置</h2>
        <p class="small muted">
          每次应用一个属性，完成后读回确认。多个属性不构成原子事务。
        </p>
      </div>
    </div>
    <div
      class="iio-category-tabs"
      role="tablist"
      aria-label="IIO 配置分类"
      v-selection-rail="{ value: category, selector: 'button.selected' }"
      data-selection-reveal="#iio-tab-panel .iio-attribute-description"
    >
      <button
        v-for="item in categories"
        :id="`iio-tab-${item.id}`"
        :key="item.id"
        role="tab"
        aria-controls="iio-tab-panel"
        :aria-selected="category === item.id"
        :class="{ selected: category === item.id }"
        @click="
          category = item.id;
          validation = '';
        "
      >
        {{ item.label }}
      </button>
    </div>
    <div v-if="validation" class="notice error" role="alert">
      {{ validation }}
    </div>
    <div v-if="telemetry.source === 'device' && telemetry.serviceCapabilities?.readOnly" class="notice">
      当前设备服务仅开放读取。参数写入、采集触发和缓冲区修改尚未开放。
    </div>
    <SoundStatusPanel v-if="category === 'sound'" :telemetry="telemetry" />
    <div v-if="category === 'buffer'" class="notice">
      先关闭对应设备的 buffer，再修改容量或扫描通道，最后按需开启。开关 buffer
      不会改变原始／特征采集模式；真实接入时由后端协调正在使用该缓冲区的消费者。
    </div>
    <div
      v-if="category !== 'sound'"
      id="iio-tab-panel"
      role="tabpanel"
      :aria-labelledby="`iio-tab-${category}`"
      class="iio-attribute-list"
    >
      <div
        v-for="d in displayed"
        :key="d.key"
        class="iio-attribute-row"
        :data-iio-key="d.key"
      >
        <div class="iio-attribute-description" data-motion-reveal>
          <div>
            <strong>{{ d.label }}</strong
            ><span class="tiny-tag">{{
              d.device === "feature" ? "特征设备" : "原始设备"
            }}</span
            ><LockKeyhole v-if="d.access === 'read'" :size="12" />
          </div>
          <code>{{ d.path }}</code>
          <p>{{ d.description }}</p>
          <p v-if="telemetry.attributeCapabilities?.[d.key]?.supported === false" class="text-amber">
            此型号不支持此属性。
          </p>
          <p v-else-if="telemetry.attributeCapabilities?.[d.key]?.present === false" class="text-amber">
            {{ capabilityReasonText(telemetry.attributeCapabilities[d.key]!.reason) }}
          </p>
          <p v-if="telemetry.attributes[d.key]?.error" class="text-amber">
            {{ telemetry.attributes[d.key]?.error }}
          </p>
        </div>
        <div class="iio-current-value">
          <span>当前读回</span><strong>{{ formatted(d) }}</strong
          ><small v-if="telemetry.attributes[d.key]?.at">{{
            new Date(telemetry.attributes[d.key]!.at).toLocaleTimeString(
              "zh-CN",
              { timeZone: "Asia/Shanghai", hour12: false },
            )
          }}</small>
        </div>
        <form
          v-if="canWrite(d)"
          class="iio-write-control"
          @submit.prevent="apply(d)"
        >
          <select
            v-if="d.options?.length"
            :value="value(d)"
            :aria-label="`${d.label}待应用值`"
            :disabled="busy || !connected"
            @change="drafts[d.key] = ($event.target as HTMLSelectElement).value"
          >
            <option v-if="!value(d)" value="" disabled>请选择</option>
            <option
              v-for="option in d.options"
              :key="option.value"
              :value="option.value"
            >
              {{ option.label }}
            </option>
          </select>
          <input
            v-else
            :value="value(d)"
            :type="d.kind === 'number' ? 'number' : 'text'"
            :min="d.min"
            :max="d.max"
            :step="d.step || 1"
            :aria-label="`${d.label}待应用值`"
            :disabled="busy || !connected"
            @input="drafts[d.key] = ($event.target as HTMLInputElement).value"
          />
          <button
            class="button secondary small-button"
            :disabled="
              busy ||
              !connected ||
              !value(d) ||
              value(d) === current(d) ||
              !telemetry.attributes[d.key]
            "
            :aria-label="`应用${d.label}`"
          >
            <Check :size="14" />应用
          </button>
        </form>
        <span
          v-else-if="d.access !== 'read' && writeReason(d)"
          class="small muted iio-locked-note"
        >{{ writeReason(d) }}</span>
        <span
          v-else-if="d.path === 'sensor_firmware_update'"
          class="small muted iio-locked-note"
          >尚无已验证镜像，未开放升级操作</span
        >
        <span v-else class="small muted iio-readonly"
          ><ChevronRight :size="14" />只读</span
        >
      </div>
      <div v-if="!displayed.length" class="empty-state">
        <h3>此型号没有这些属性</h3>
      </div>
    </div>
  </section>
</template>
