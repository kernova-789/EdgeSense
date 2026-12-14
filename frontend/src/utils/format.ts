import type { VibrationEvaluation } from "../api/types";
import { getFeatureDefinitions, type SensorModel } from "../telemetry/iio";

const shanghaiDateTime = new Intl.DateTimeFormat("zh-CN", {
  timeZone: "Asia/Shanghai",
  hour12: false,
  year: "numeric",
  month: "2-digit",
  day: "2-digit",
  hour: "2-digit",
  minute: "2-digit",
  second: "2-digit",
});

const shanghaiTime = new Intl.DateTimeFormat("zh-CN", {
  timeZone: "Asia/Shanghai",
  hour12: false,
  hour: "2-digit",
  minute: "2-digit",
  second: "2-digit",
});

export function formatTime(iso: string | null | undefined, full = false): string {
  if (!iso) return "—";
  const ms = Date.parse(iso);
  if (!Number.isFinite(ms)) return "—";
  return (full ? shanghaiDateTime : shanghaiTime).format(new Date(ms));
}

export function formatTimestampUs(us: number | null | undefined, full = true): string {
  if (typeof us !== "number" || !Number.isFinite(us) || us <= 0) return "—";
  return formatTime(new Date(us / 1000).toISOString(), full);
}

export function formatRelativeAge(ms: number | null | undefined): string {
  if (ms === null || ms === undefined || !Number.isFinite(ms)) return "尚无样本";
  if (ms < -3000) return "时间偏差";
  if (ms < 1000) return "刚刚";
  if (ms < 60_000) return `${(ms / 1000).toFixed(1)} 秒前`;
  if (ms < 3_600_000) return `${Math.floor(ms / 60_000)} 分钟前`;
  return `${(ms / 3_600_000).toFixed(1)} 小时前`;
}

export function formatBytes(bytes: number | null | undefined): string {
  if (typeof bytes !== "number" || !Number.isFinite(bytes) || bytes < 0) return "—";
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 ** 2) return `${(bytes / 1024).toFixed(1)} KiB`;
  if (bytes < 1024 ** 3) return `${(bytes / 1024 ** 2).toFixed(1)} MiB`;
  return `${(bytes / 1024 ** 3).toFixed(2)} GiB`;
}

export function formatNumber(value: number | null | undefined, digits = 2): string {
  if (typeof value !== "number" || !Number.isFinite(value)) return "—";
  return Number(value.toFixed(digits)).toLocaleString("zh-CN", {
    maximumFractionDigits: digits,
  });
}

export const MODE_LABELS: Record<string, string> = {
  alternating: "多路线交替",
  feature: "特征采集",
  raw: "定长原始振动",
  sound: "定长声音采集",
  off: "关闭自动采集",
  none: "尚未应用",
};

export const ROUTE_LABELS: Record<string, string> = {
  feature: "特征",
  raw: "原始振动",
  sound: "声音",
  none: "空闲",
};

export const CONNECTION_LABELS: Record<string, string> = {
  startup: "启动中",
  matching: "匹配波特率",
  switching: "切换波特率",
  configuring: "下发采样参数",
  verifying: "验证链路",
  ready: "链路就绪",
  backoff: "断线退避重试",
  stopped: "已停止",
};

export const IDLE_REASON_LABELS: Record<string, string> = {
  none: "执行中",
  interval: "等待下轮轮询",
  buffer_disabled: "等待 IIO 缓冲开启",
  buffer_full: "缓冲已满等待消费",
  route_retry: "路线重试退避",
  manual_queued: "等待手动请求",
  control_busy: "串口控制独占中",
  off: "自动采集已关闭",
  firmware_blocked: "固件升级阻塞",
  offline: "传感器离线",
  matching: "搜索传感器波特率",
};

export const POLL_MODE_LABELS: Record<string, string> = {
  fixed: "固定周期",
  adaptive: "自适应周期",
};

export const CLOCK_LABELS: Record<string, string> = {
  realtime: "Realtime (系统挂钟)",
  monotonic: "Monotonic (单调时钟)",
  monotonic_raw: "Monotonic Raw (原始晶振)",
  boottime: "Boottime (含休眠单调)",
  tai: "TAI (国际原子时)",
};

export const WORK_KIND_LABELS: Record<string, string> = {
  steady: "稳态运行",
  start: "开机启动",
  stop: "停机",
  maintenance: "维护保养",
  replacement: "更换传感器",
  load: "负载/工况调整",
};

export const FEATURE_ENABLE_BITS: Array<{
  key: string;
  mask: number;
  label: string;
  desc: string;
}> = [
  { key: "accelXHighFreqRms", mask: 32, label: "X 轴高频加速度", desc: "bit5 (32) · 高频冲击能量" },
  { key: "accelYHighFreqRms", mask: 16, label: "Y 轴高频加速度", desc: "bit4 (16) · 高频冲击能量" },
  { key: "accelZHighFreqRms", mask: 8, label: "Z 轴高频加速度", desc: "bit3 (8) · 高频冲击能量" },
  { key: "velocityXLowFreqRms", mask: 4, label: "X 轴低频速度", desc: "bit2 (4) · 10–1000 Hz 速度烈度" },
  { key: "velocityYLowFreqRms", mask: 2, label: "Y 轴低频速度", desc: "bit1 (2) · 10–1000 Hz 速度烈度" },
  { key: "velocityZLowFreqRms", mask: 1, label: "Z 轴低频速度", desc: "bit0 (1) · 10–1000 Hz 速度烈度" },
];

export const ASSESSMENT_LABELS: Record<string, string> = {
  unassessed: "未评估",
  normal: "正常",
  warning: "预警",
  abnormal: "异常",
  insufficient: "样本不足",
};

export const SEVERITY_LABELS: Record<string, string> = {
  info: "信息",
  warning: "需关注",
  critical: "严重",
};

const featureLabelMap: Record<string, string> = {
  vibration_waveform: "三轴振动波形 (批次)",
  vibration_iio_block: "三轴振动波形 (批次)",
  sound_waveform: "声音波形 (批次)",
  raw_sound_iio: "声音波形 (批次)",
  feature_iio_scan: "特征扫描帧",
};
for (const model of ["xyzs", "xyz"] as SensorModel[]) {
  for (const def of getFeatureDefinitions(model)) {
    featureLabelMap[def.key] = def.label;
  }
}

export function metricLabel(dataType: string): string {
  return featureLabelMap[dataType] || dataType;
}

export function zoneTone(zone: string): "ok" | "info" | "warn" | "danger" | "neutral" {
  if (zone === "A") return "ok";
  if (zone === "B") return "info";
  if (zone === "C") return "warn";
  if (zone === "D") return "danger";
  return "neutral";
}

export function zoneDescription(zone: string): string {
  if (zone === "A") return "优良（新投运标准）";
  if (zone === "B") return "良好（可长期运行）";
  if (zone === "C") return "注意（限期检修评估）";
  if (zone === "D") return "危险（可能造成设备损伤）";
  return "未满足评估前提";
}

export function downloadTextFile(filename: string, content: string, mime: string) {
  const url = URL.createObjectURL(new Blob([content], { type: mime }));
  const link = document.createElement("a");
  link.href = url;
  link.download = filename;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

export function downloadJson(filename: string, value: unknown) {
  downloadTextFile(filename, JSON.stringify(value, null, 2), "application/json;charset=utf-8");
}

export function toShanghaiDateTimeInput(ms: number): string {
  return new Date(ms + 8 * 3600_000).toISOString().slice(0, 19);
}

export function parseShanghaiDateTimeInputUs(text: string, originalUs?: number): number {
  const us = Date.parse(`${text}+08:00`) * 1000;
  // 表单只显示到秒。未更改的事件边界保留 Replay 的微秒精度。
  if (originalUs != null && us === Math.floor(originalUs / 1_000_000) * 1_000_000) return originalUs;
  return us;
}

export function zoneScaleMax(evaluation: VibrationEvaluation) {
  const [ab, bc, cd] = evaluation.boundariesMmS;
  return Math.max(cd * 1.35, bc * 1.6, ab * 2, 1, (evaluation.velocityMmS ?? 0) * 1.15);
}
