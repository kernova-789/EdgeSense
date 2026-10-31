<script setup lang="ts">
import { computed } from "vue";
import { capabilityReasonText, serviceActionReason } from "../capabilities";
import type { SensorTelemetry } from "../telemetry/types";

const props = defineProps<{ telemetry: SensorTelemetry }>();
const reason = computed(() => {
  const capability = props.telemetry.deviceCapabilities?.soundCapture;
  return capability && !capability.available
    ? capabilityReasonText(capability.reason)
    : "声音状态来自驱动读回，完整采集结果在声音波形页查看。";
});
function attribute(path: string) {
  const result = props.telemetry.attributes[`sound/${path}`];
  return result?.error ? "—" : (result?.value ?? "未读回");
}
</script>

<template>
  <section class="glass" aria-label="声音设备只读状态">
    <div class="section-heading">
      <div>
        <h2>声音设备状态 <span class="tiny-tag">只读</span></h2>
        <p class="small muted">{{ reason }}</p>
      </div>
    </div>
    <dl class="telemetry-status-list">
      <div><dt>型号能力</dt><dd>{{ telemetry.deviceCapabilities?.soundCapture.supported ? "支持声音" : "未确认或不支持" }}</dd></div>
      <div><dt>服务能力</dt><dd>{{ serviceActionReason(telemetry.serviceCapabilities, "soundCapture", telemetry.source === "mock") || "已开放声音采集" }}</dd></div>
      <div><dt>实例状态</dt><dd>{{ !telemetry.mapping.soundDevice ? "声音设备尚未发现" : !telemetry.soundStatus ? "尚无有效状态读回" : telemetry.soundStatus.active ? "驱动正在处理声音" : telemetry.soundStatus.captures === 0 ? "空闲，尚无成功采集记录" : "空闲" }}</dd></div>
      <div><dt>声音 IIO 设备</dt><dd>{{ telemetry.mapping.soundDevice || "尚未发现" }}</dd></div>
      <div><dt>设备名称</dt><dd>{{ telemetry.mapping.soundName || "未提供" }}</dd></div>
      <div><dt>采样率</dt><dd>{{ attribute("sampling_frequency") }} Hz</dd></div>
      <div><dt>定长点数</dt><dd>{{ attribute("sound_batch_samples") }}</dd></div>
      <template v-if="telemetry.soundStatus">
        <div><dt>当前状态</dt><dd>{{ telemetry.soundStatus.active ? "处理中" : "空闲" }}</dd></div>
        <div><dt>最近包数 / 累计成功次数</dt><dd>{{ telemetry.soundStatus.packets }} / {{ telemetry.soundStatus.captures }}</dd></div>
        <div><dt>序号异常 / CRC 错误</dt><dd>{{ telemetry.soundStatus.sequenceGaps }} / {{ telemetry.soundStatus.crcErrors }}</dd></div>
        <div><dt>忽略字节 / 缓冲丢弃</dt><dd>{{ telemetry.soundStatus.ignoredBytes }} / {{ telemetry.soundStatus.bufferDrops }}</dd></div>
        <div><dt>驱动返回码</dt><dd>{{ telemetry.soundStatus.error }}</dd></div>
      </template>
    </dl>
    <p v-if="telemetry.attributes['sound/sound_capture_status']?.error" class="text-amber">
      {{ telemetry.attributes['sound/sound_capture_status']?.error }}
    </p>
    <p v-else-if="!telemetry.soundStatus" class="small muted">尚无有效的声音状态读回。</p>
    <p class="small muted">状态计数不证明已取得完整声音批次；原始声音为未标定计数，不是声压或 dB SPL。</p>
  </section>
</template>
