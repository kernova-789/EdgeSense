<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, watch } from "vue";
import { chartNumber as number, chartTime } from "../telemetry/chartFormatting";

const props = withDefaults(
  defineProps<{
    series: Array<{ name: string; color?: string; values: number[] }>;
    sampleRate?: number;
    timestamps?: number[];
    /** Explicit FFT bins, in Hz; preferred to deriving bins from the Nyquist limit. */
    frequencies?: number[];
    mode?: "waveform" | "spectrum" | "history";
    unit?: string;
    height?: number;
    emptyText?: string;
    analysis?: boolean;
    axisControls?: boolean;
    waveformName?: string;
    hiddenSeries?: string[];
  }>(),
  { mode: "waveform", unit: "", height: 240, emptyText: "等待传感器数据" },
);
const emit = defineEmits<{ "update:hiddenSeries": [names: string[]] }>();

const canvas = ref<HTMLCanvasElement | null>(null);
const width = ref(640);
const textScale = ref(1);
const boldText = ref(false);
const localHidden = ref(new Set<string>());
const hidden = computed({
  get: () =>
    props.hiddenSeries === undefined
      ? localHidden.value
      : new Set(props.hiddenSeries),
  set: (value: Set<string>) => {
    localHidden.value = value;
    emit("update:hiddenSeries", [...value]);
  },
});
const pointer = ref<number | null>(null);
const shortScreen = typeof window !== "undefined" && window.matchMedia?.("(min-width: 721px) and (max-height: 720px)");
const short = ref(Boolean(shortScreen && shortScreen.matches));
function syncHeight() { short.value = Boolean(shortScreen && shortScreen.matches); }
const chartHeight = computed(() => Math.max(160, Math.min(short.value ? 176 : 520, props.height)));
const seriesWithData = computed(() =>
  props.series.filter(
    (series) => series.values.length > 1 && series.values.some(Number.isFinite),
  ),
);
const visibleSeries = computed(() =>
  seriesWithData.value.filter((series) => !hidden.value.has(series.name)),
);
const count = computed(() =>
  Math.max(0, ...seriesWithData.value.map((series) => series.values.length)),
);
const hasSampleRate = computed(
  () => Number.isFinite(props.sampleRate) && props.sampleRate! > 0,
);
const xValues = computed<number[]>(() => {
  const n = count.value;
  if (n < 2) return [];
  if (props.mode === "history") {
    const times = props.timestamps;
    return times?.length === n &&
      times.every(
        (time, index) =>
          Number.isFinite(time) && (index === 0 || time > times[index - 1]!),
      )
      ? times
      : [];
  }
  if (props.mode === "spectrum" && props.frequencies) {
    return props.frequencies.length === n &&
      props.frequencies.every(
        (frequency, index) =>
          Number.isFinite(frequency) &&
          frequency >= 0 &&
          (index === 0 || frequency > props.frequencies![index - 1]!),
      )
      ? props.frequencies
      : [];
  }
  if (!hasSampleRate.value) return [];
  return Array.from({ length: n }, (_, index) =>
    props.mode === "spectrum"
      ? (index * props.sampleRate!) / (2 * (n - 1))
      : (index * 1000) / props.sampleRate!,
  );
});
const hasData = computed(
  () => xValues.value.length > 1 && visibleSeries.value.length > 0,
);
const emptyMessage = computed(() => {
  if (!seriesWithData.value.length) return props.emptyText;
  if (!visibleSeries.value.length)
    return props.axisControls
      ? "请勾选上方轴按钮以显示波形；采集与诊断仍在继续"
      : "点击图例，显示至少一条曲线";
  if (props.mode === "history") return "等待带有效时间戳的特征历史";
  if (!hasSampleRate.value && !props.frequencies) return "等待有效采样率";
  return "数据坐标不完整，等待下一批数据";
});
const modeName = computed(() =>
  props.mode === "spectrum"
    ? "单边幅值谱"
    : props.mode === "history"
      ? "特征变化"
      : (props.waveformName || "原始振动波形"),
);
const axisName = computed(() =>
  props.mode === "spectrum"
    ? "频率 · Hz"
    : props.mode === "history"
      ? "采集时间"
      : "相对时间 · ms",
);
const zoom = ref(1);
const pan = ref(0);
const fixedY = ref<[number, number] | null>(null);
const yLow = ref("");
const yHigh = ref("");
const axisError = ref("");
const windowSize = computed(() =>
  Math.max(2, Math.ceil(count.value / zoom.value)),
);
const startIndex = computed(() =>
  Math.floor(Math.max(0, count.value - windowSize.value) * pan.value),
);
const endIndex = computed(() =>
  Math.min(count.value, startIndex.value + windowSize.value),
);
function applyY() {
  const low = Number(yLow.value),
    high = Number(yHigh.value);
  if (
    !yLow.value.trim() ||
    !yHigh.value.trim() ||
    !Number.isFinite(low) ||
    !Number.isFinite(high) ||
    low >= high
  ) {
    axisError.value = "请输入有限数值，且下限小于上限。";
    return;
  }
  fixedY.value = [low, high];
  axisError.value = "";
}
function lockY() {
  yLow.value = String(Number(autoY.value[0].toPrecision(6)));
  yHigh.value = String(Number(autoY.value[1].toPrecision(6)));
  applyY();
}
function resetView() {
  zoom.value = 1;
  pan.value = 0;
  fixedY.value = null;
  axisError.value = "";
  pointer.value = null;
}
const autoY = computed(() => {
  let min = Infinity;
  let max = -Infinity;
  for (const series of visibleSeries.value)
    for (let i = startIndex.value; i < endIndex.value; i++) {
      const value = series.values[i]!;
      if (!Number.isFinite(value)) continue;
      min = Math.min(min, value);
      max = Math.max(max, value);
    }
  if (!Number.isFinite(min)) return [0, 1] as const;
  if (props.mode === "spectrum")
    return [0, Math.max(max * 1.12, 0.001)] as const;
  if (props.mode === "waveform") {
    const bound = Math.max(Math.abs(min), Math.abs(max), 0.001) * 1.12;
    return [-bound, bound] as const;
  }
  const margin = Math.max((max - min) * 0.12, Math.abs(max) * 0.02, 0.001);
  return [min - margin, max + margin] as const;
});
const yDomain = computed(() => fixedY.value ?? autoY.value);
const inset = computed(() => ({
  left: 60 * textScale.value,
  right: 16,
  top: 24 * textScale.value,
  bottom: 36 * textScale.value,
}));
const plotWidth = computed(() =>
  Math.max(1, width.value - inset.value.left - inset.value.right),
);
const plotHeight = computed(
  () => chartHeight.value - inset.value.top - inset.value.bottom,
);
const xMin = computed(() => xValues.value[startIndex.value] ?? 0);
const xMax = computed(() => xValues.value[endIndex.value - 1] ?? 1);
const xAt = (index: number) =>
  inset.value.left +
  ((xValues.value[index]! - xMin.value) / (xMax.value - xMin.value)) *
    plotWidth.value;
const yAt = (value: number) =>
  inset.value.top +
  (1 - (value - yDomain.value[0]) / (yDomain.value[1] - yDomain.value[0])) *
    plotHeight.value;

// Retain the minimum and maximum within each horizontal pixel, in source order.
// This limits drawing cost while preserving short impulses in large frames.
const paths = computed(() =>
  visibleSeries.value.map((series) => {
    const points: Array<[number, number] | null> = [];
    let bucket = -1;
    let minimum = -1;
    let maximum = -1;
    const flush = () => {
      for (const index of [...new Set([minimum, maximum])]
        .filter((index) => index >= 0)
        .sort((a, b) => a - b)) {
        points.push([xAt(index), yAt(series.values[index]!)]);
      }
    };
    for (
      let index = startIndex.value;
      index < Math.min(series.values.length, endIndex.value);
      index++
    ) {
      const value = series.values[index]!;
      if (!Number.isFinite(value)) {
        flush();
        points.push(null);
        bucket = -1;
        minimum = maximum = -1;
        continue;
      }
      const nextBucket = Math.floor(xAt(index));
      if (nextBucket !== bucket) {
        flush();
        bucket = nextBucket;
        minimum = maximum = index;
      } else {
        if (value < series.values[minimum]!) minimum = index;
        if (value > series.values[maximum]!) maximum = index;
      }
    }
    flush();
    return { series, points };
  }),
);

function xLabel(value: number, precise = false) {
  if (props.mode === "history") {
    return chartTime(value, precise || xMax.value - xMin.value < 60000);
  }
  return `${number(value)}${precise ? (props.mode === "spectrum" ? " Hz" : " ms") : ""}`;
}
const activeIndex = computed(() => {
  if (pointer.value === null || !hasData.value) return null;
  const target =
    xMin.value +
    ((pointer.value - inset.value.left) / plotWidth.value) *
      (xMax.value - xMin.value);
  let low = 0;
  let high = xValues.value.length - 1;
  while (low < high) {
    const mid = Math.floor((low + high) / 2);
    if (xValues.value[mid]! < target) low = mid + 1;
    else high = mid;
  }
  return low > 0 &&
    target - xValues.value[low - 1]! < xValues.value[low]! - target
    ? low - 1
    : low;
});
const tooltipWidth = computed(() =>
  Math.min(width.value - 8, 176 * textScale.value),
);
const tooltipLeft = computed(() =>
  Math.max(
    4,
    Math.min(width.value - tooltipWidth.value - 4, (pointer.value ?? 0) + 14),
  ),
);
const tooltipValues = computed(() =>
  activeIndex.value === null
    ? []
    : visibleSeries.value.map((series) => ({
        name: series.name,
        value: series.values[activeIndex.value!],
        color: colorFor(series),
      })),
);
function colorFor(series: { name: string; color?: string }) {
  return (
    series.color ??
    [
      "var(--signal-1)",
      "var(--signal-2)",
      "var(--signal-3)",
      "#b18bd3",
      "#d982a0",
    ][
      Math.max(
        0,
        props.series.findIndex((item) => item.name === series.name),
      ) % 5
    ]!
  );
}
function toggle(name: string) {
  const next = new Set(hidden.value);
  if (next.has(name)) next.delete(name);
  else next.add(name);
  hidden.value = next;
}
function onPointer(event: PointerEvent) {
  const bounds = canvas.value?.getBoundingClientRect();
  if (!bounds || !hasData.value) return;
  pointer.value = Math.max(
    inset.value.left,
    Math.min(width.value - inset.value.right, event.clientX - bounds.left),
  );
}

let resizeObserver: ResizeObserver | undefined;
let themeObserver: MutationObserver | undefined;
let intersectionObserver: IntersectionObserver | undefined;
let inViewport = false;
let frame = 0;
let destroyed = false;
function syncTypography() {
  const root = document.documentElement;
  const scale = Number.parseFloat(
    getComputedStyle(root).getPropertyValue("--ui-text-scale"),
  );
  textScale.value = Number.isFinite(scale)
    ? Math.max(1, Math.min(1.5, scale))
    : 1;
  boldText.value = root.dataset.textWeight === "bold";
}
function scheduleDraw() {
  if (frame || destroyed || !inViewport || document.hidden) return;
  frame = requestAnimationFrame(() => {
    frame = 0;
    if (inViewport && !document.hidden) {
      draw();
    }
  });
}
function releaseBitmap() {
  // CSS controls layout size. Discard only the offscreen backing store so a
  // trip through all 29 Retina charts does not keep every bitmap resident.
  const element = canvas.value;
  if (element && (element.width !== 1 || element.height !== 1)) {
    element.width = 1;
    element.height = 1;
  }
}
function draw() {
  const element = canvas.value;
  const context = element?.getContext("2d");
  if (!element || !context) return false;
  const ratio = Math.min(window.devicePixelRatio || 1, 2);
  const pixelWidth = Math.round(width.value * ratio);
  const pixelHeight = Math.round(chartHeight.value * ratio);
  if (element.width !== pixelWidth || element.height !== pixelHeight) {
    element.width = pixelWidth;
    element.height = pixelHeight;
  }
  context.setTransform(ratio, 0, 0, ratio, 0, 0);
  context.clearRect(0, 0, width.value, chartHeight.value);
  if (!hasData.value) return true;
  const css = getComputedStyle(element);
  const variable = (name: string, fallback: string) =>
    css.getPropertyValue(name).trim() || fallback;
  const resolveColor = (color: string) =>
    color.replace(/var\((--[\w-]+)\)/g, (_, name: string) =>
      variable(name, "#4b989a"),
    );
  const muted = variable("--muted", "#738594");
  const line = variable("--line", "#dfe7eb");
  context.font = `${boldText.value ? 650 : 400} ${11 * textScale.value}px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif`;
  context.textBaseline = "middle";
  context.lineWidth = 1;
  for (let i = 0; i <= 4; i++) {
    const y = inset.value.top + (i / 4) * plotHeight.value;
    context.strokeStyle = line;
    context.setLineDash([3, 5]);
    context.beginPath();
    context.moveTo(inset.value.left, y);
    context.lineTo(width.value - inset.value.right, y);
    context.stroke();
    context.setLineDash([]);
    context.fillStyle = muted;
    context.textAlign = "right";
    context.fillText(
      number(
        yDomain.value[1] - (i / 4) * (yDomain.value[1] - yDomain.value[0]),
      ),
      inset.value.left - 10 * textScale.value,
      y,
    );
  }
  const tickCount = width.value < 420 * textScale.value ? 2 : 4;
  for (let i = 0; i <= tickCount; i++) {
    const x = inset.value.left + (i / tickCount) * plotWidth.value;
    context.fillStyle = muted;
    context.textAlign = i === 0 ? "left" : i === tickCount ? "right" : "center";
    context.fillText(
      xLabel(xMin.value + (i / tickCount) * (xMax.value - xMin.value)),
      x,
      chartHeight.value - 15 * textScale.value,
    );
  }
  context.textAlign = "left";
  context.fillText(props.unit || "幅值", 8, 10 * textScale.value);
  context.save();
  context.beginPath();
  context.rect(
    inset.value.left,
    inset.value.top - 1,
    plotWidth.value,
    plotHeight.value + 2,
  );
  context.clip();
  for (const { series, points } of paths.value) {
    context.strokeStyle = resolveColor(colorFor(series));
    context.lineWidth = 1.65;
    context.lineJoin = "round";
    context.beginPath();
    let drawing = false;
    for (const point of points) {
      if (!point) {
        drawing = false;
        continue;
      }
      if (drawing) context.lineTo(point[0], point[1]);
      else context.moveTo(point[0], point[1]);
      drawing = true;
    }
    context.stroke();
  }
  if (activeIndex.value !== null) {
    const x = xAt(activeIndex.value);
    context.setLineDash([4, 4]);
    context.strokeStyle = muted;
    context.lineWidth = 1;
    context.beginPath();
    context.moveTo(x, inset.value.top);
    context.lineTo(x, chartHeight.value - inset.value.bottom);
    context.stroke();
    context.setLineDash([]);
    for (const series of visibleSeries.value) {
      const value = series.values[activeIndex.value];
      if (value === undefined || !Number.isFinite(value)) continue;
      context.fillStyle = resolveColor(colorFor(series));
      context.beginPath();
      context.arc(x, yAt(value), 3, 0, Math.PI * 2);
      context.fill();
    }
  }
  context.restore();
  return true;
}

watch(
  [
    () => props.series,
    () => props.sampleRate,
    () => props.timestamps,
    () => props.frequencies,
    () => props.mode,
    () => props.unit,
    chartHeight,
    width,
    hidden,
    pointer,
    textScale,
    boldText,
    zoom,
    pan,
    fixedY,
  ],
  scheduleDraw,
);
// Telemetry is an immutable snapshot. Watching array identities avoids walking
// every sample on every pointer move or clock update, including offscreen plots.
const onVisibility = () => {
  if (document.hidden) {
    cancelAnimationFrame(frame);
    frame = 0;
  } else scheduleDraw();
};
onMounted(() => {
  if (shortScreen) shortScreen.addEventListener("change", syncHeight);
  const element = canvas.value!;
  releaseBitmap();
  syncTypography();
  width.value = Math.max(160, element.clientWidth);
  resizeObserver = new ResizeObserver(([entry]) => {
    width.value = Math.max(160, entry!.contentRect.width);
    scheduleDraw();
  });
  resizeObserver.observe(element);
  if (typeof IntersectionObserver === "undefined") inViewport = true;
  else {
    intersectionObserver = new IntersectionObserver(
      ([entry]) => {
        inViewport = entry?.isIntersecting ?? false;
        if (inViewport) {
          scheduleDraw();
        } else {
          cancelAnimationFrame(frame);
          frame = 0;
          pointer.value = null;
          releaseBitmap();
        }
      },
      { rootMargin: "120px 0px" },
    );
    intersectionObserver.observe(element);
  }
  document.addEventListener("visibilitychange", onVisibility);
  themeObserver = new MutationObserver(() => {
    syncTypography();
    scheduleDraw();
  });
  themeObserver.observe(document.documentElement, {
    attributes: true,
    attributeFilter: [
      "data-theme",
      "data-color-theme",
      "data-text-weight",
      "data-text-contrast",
      "data-text-size",
      "style",
    ],
  });
  scheduleDraw();
});
onBeforeUnmount(() => {
  if (shortScreen) shortScreen.removeEventListener("change", syncHeight);
  destroyed = true;
  resizeObserver?.disconnect();
  intersectionObserver?.disconnect();
  themeObserver?.disconnect();
  document.removeEventListener("visibilitychange", onVisibility);
  cancelAnimationFrame(frame);
});
</script>

<template>
  <figure class="signal-chart" :aria-label="modeName">
    <details v-if="analysis" class="chart-analysis">
      <summary>分析显示</summary>
      <div class="chart-analysis-controls">
        <button class="button secondary" @click="lockY">锁定当前纵轴</button
        ><button
          class="button secondary"
          @click="
            fixedY = null;
            axisError = '';
          "
        >
          自动纵轴</button
        ><label
          >纵轴下限<input
            v-model="yLow"
            type="number"
            step="any"
            aria-label="纵轴下限" /></label
        ><label
          >纵轴上限<input
            v-model="yHigh"
            type="number"
            step="any"
            aria-label="纵轴上限" /></label
        ><button class="button secondary" @click="applyY">应用纵轴</button
        ><label
          >局部放大<select v-model.number="zoom" aria-label="局部放大">
            <option :value="1">完整视图</option>
            <option :value="2">2 倍</option>
            <option :value="4">4 倍</option>
            <option :value="8">8 倍</option>
          </select></label
        ><label v-if="zoom > 1"
          >窗口位置<input
            v-model.number="pan"
            type="range"
            min="0"
            max="1"
            step="0.01"
            aria-label="窗口位置" /></label
        ><button class="button secondary" @click="resetView">复位视图</button>
      </div>
      <p v-if="axisError" role="alert" class="small text-amber">
        {{ axisError }}
      </p>
      <p class="small muted">
        使用控件放大和移动，触摸图表保留页面纵向滚动。{{
          fixedY ? "纵轴已固定，超出范围的值会被裁剪。" : "纵轴自动范围。"
        }}
      </p>
    </details>
    <div
      class="signal-chart-key"
      :class="{ 'axis-controls-key': axisControls }"
    >
      <div
        class="signal-chart-legends"
        :class="{ 'axis-controls': axisControls }"
        role="group"
        :aria-label="axisControls ? `${modeName}显示轴` : '显示的曲线'"
      >
        <button
          v-for="series in props.series"
          :key="series.name"
          type="button"
          class="signal-chart-legend"
          :class="{ 'is-hidden': hidden.has(series.name) }"
          :aria-pressed="!hidden.has(series.name)"
          @click="toggle(series.name)"
        >
          <span v-if="axisControls" class="axis-choice-check" aria-hidden="true"
            ><svg
              v-if="!hidden.has(series.name)"
              viewBox="0 0 16 16"
              fill="none"
            >
              <path
                d="m3 8 3 3 7-7"
                stroke="currentColor"
                stroke-width="2"
                stroke-linecap="round"
                stroke-linejoin="round"
              /></svg
          ></span>
          <i :style="{ background: colorFor(series) }" />
          <span>{{ series.name }}</span>
        </button>
      </div>
      <span class="signal-axis-name">{{ axisName }}</span>
    </div>
    <div class="signal-chart-plot" :style="{ height: `${chartHeight}px` }">
      <canvas
        ref="canvas"
        :style="{ height: `${chartHeight}px` }"
        role="img"
        :aria-label="`${modeName}，${hasData ? `${count} 个数据点，纵轴单位 ${unit || '幅值'}${axisControls ? `，显示 ${visibleSeries.map((series) => series.name).join('、')}` : ''}` : emptyMessage}`"
        @pointermove="onPointer"
        @pointerdown="onPointer"
        @pointerleave="pointer = null"
        @pointercancel="pointer = null"
      />
      <div v-if="!hasData" class="signal-chart-empty" role="status">
        <svg
          width="46"
          height="30"
          viewBox="0 0 46 30"
          fill="none"
          aria-hidden="true"
        >
          <path
            d="M1 16h10l5-12 9 23 6-17 4 6h10"
            stroke="currentColor"
            stroke-width="1.5"
            stroke-linecap="round"
            stroke-linejoin="round"
          />
        </svg>
        <span>{{ emptyMessage }}</span>
      </div>
      <div
        v-else-if="activeIndex !== null"
        class="signal-chart-tooltip"
        :style="{ left: `${tooltipLeft}px`, maxWidth: `${tooltipWidth}px` }"
        aria-hidden="true"
      >
        <strong>{{ xLabel(xValues[activeIndex]!, true) }}</strong>
        <div v-for="item in tooltipValues" :key="item.name">
          <i :style="{ background: item.color }" /><span>{{ item.name }}</span
          ><b>{{ number(item.value!) }} {{ unit }}</b>
        </div>
      </div>
    </div>
    <figcaption class="signal-chart-caption">
      {{
        hasData
          ? `${count.toLocaleString()} 点${mode === "waveform" ? ` · ${number(sampleRate!)} Hz 采样` : ""} · 轻触图表查看数值`
          : seriesWithData.length && !visibleSeries.length
            ? "当前曲线已全部隐藏，可随时重新勾选"
            : "收到有效数据后显示曲线"
      }}
    </figcaption>
  </figure>
</template>

<style scoped>
.signal-chart {
  width: 100%;
  min-width: 0;
  margin: 0;
  color: var(--text);
}
.chart-analysis {
  margin-bottom: 10px;
  padding: 8px 12px;
  border-radius: var(--radius-sm);
  border: 1px solid var(--border);
  background: var(--bg-subtle);
  font-size: 12px;
}
.chart-analysis summary {
  cursor: pointer;
  font-weight: 600;
  color: var(--text-secondary);
  user-select: none;
}
.chart-analysis-controls {
  display: flex;
  flex-wrap: wrap;
  align-items: flex-end;
  gap: 8px 10px;
  margin-top: 10px;
}
.chart-analysis-controls label {
  display: inline-flex;
  flex-direction: column;
  gap: 4px;
  font-size: 11px;
  color: var(--muted);
}
.chart-analysis-controls input[type="number"],
.chart-analysis-controls select {
  height: 30px;
  width: 96px;
  padding: 0 8px;
  border-radius: var(--radius-sm);
  border: 1px solid var(--border-strong);
  background: var(--bg-surface);
  color: var(--text);
  font-size: 12px;
}
.chart-analysis-controls .button.secondary {
  height: 30px;
  padding: 0 10px;
  border-radius: var(--radius-sm);
  border: 1px solid var(--border-strong);
  background: var(--bg-surface);
  color: var(--text);
  font-size: 12px;
  cursor: pointer;
}
.chart-analysis-controls .button.secondary:hover {
  background: var(--bg-hover);
}
.chart-analysis .small {
  margin: 8px 0 0;
  font-size: 12px;
}
.chart-analysis .text-amber {
  color: var(--warn);
}
.signal-chart-key {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  min-height: 40px;
  margin-bottom: 5px;
}
.signal-chart-legends {
  display: flex;
  flex-wrap: wrap;
  gap: 3px 12px;
}
.signal-chart-legend {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 7px;
  min-width: 44px;
  min-height: 44px;
  padding: 5px 3px;
  border: 0;
  background: transparent;
  color: var(--text);
  font: inherit;
  font-size: calc(12px * var(--ui-text-scale, 1));
  cursor: pointer;
  border-radius: 8px;
}
.signal-chart-legend i,
.signal-chart-tooltip i {
  flex: 0 0 auto;
  width: 7px;
  height: 7px;
  border-radius: 50%;
}
.signal-chart-legend.is-hidden {
  opacity: 0.38;
  text-decoration: line-through;
}
.signal-chart-legend:focus-visible {
  outline: 2px solid var(--green);
  outline-offset: 2px;
}
.axis-controls-key {
  flex-wrap: wrap;
}
.axis-controls {
  gap: 8px;
  min-width: 0;
}
.axis-controls .signal-chart-legend {
  position: relative;
  padding: 8px 12px;
  border: 1px solid var(--line);
  background: var(--surface-soft);
}
.axis-controls .signal-chart-legend::before {
  content: "";
  position: absolute;
  inset: 0;
  border-radius: inherit;
  pointer-events: none;
  opacity: 0;
  background: linear-gradient(
    125deg,
    color-mix(in srgb, var(--green) 12%, transparent),
    transparent 70%
  );
  box-shadow: 0 5px 12px color-mix(in srgb, var(--green) 14%, transparent);
}
.axis-controls .signal-chart-legend[aria-pressed="true"] {
  border-color: var(--green);
}
.axis-controls .signal-chart-legend.is-hidden {
  opacity: 1;
  text-decoration: none;
  color: var(--muted);
}
.axis-choice-check {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 18px;
  height: 18px;
  flex: 0 0 18px;
  border-radius: 5px;
  border: 1px solid var(--muted);
}
[aria-pressed="true"] > .axis-choice-check {
  color: var(--green);
  border-color: currentColor;
  background: var(--surface-solid);
}
.axis-choice-check svg {
  width: 16px;
  height: 16px;
}
@media (hover: hover) and (pointer: fine) {
  .axis-controls .signal-chart-legend:hover {
    border-color: var(--green);
  }
  .axis-controls .signal-chart-legend:hover::before {
    opacity: 1;
  }
}
/* Move only the small controls; chart layout and glass surfaces stay fixed. */
@media (prefers-reduced-motion: no-preference) {
  html[data-motion="full"]:not([data-motion-paused="true"])
    .axis-controls
    .signal-chart-legend {
    transition:
      translate 180ms ease,
      scale 180ms ease,
      border-color 160ms ease;
  }
  html[data-motion="full"]:not([data-motion-paused="true"])
    .axis-controls
    .signal-chart-legend::before {
    transition: opacity 180ms ease;
  }
  html[data-motion="full"]:not([data-motion-paused="true"])
    .axis-controls
    :is(.axis-choice-check, .signal-chart-legend > i) {
    transition: scale 180ms ease;
  }
  html[data-motion="full"]:not([data-motion-paused="true"])
    .axis-controls
    .axis-choice-check
    svg {
    animation: axis-check-in 180ms ease-out;
  }
  @media (hover: hover) and (pointer: fine) {
    html[data-motion="full"]:not([data-motion-paused="true"])
      .axis-controls
      .signal-chart-legend:hover {
      translate: 0 -2px;
      scale: 1.02;
    }
    html[data-motion="full"]:not([data-motion-paused="true"])
      .axis-controls
      .signal-chart-legend:hover
      .axis-choice-check {
      scale: 1.08;
    }
    html[data-motion="full"]:not([data-motion-paused="true"])
      .axis-controls
      .signal-chart-legend:hover
      > i {
      scale: 1.25;
    }
  }
}
@keyframes axis-check-in {
  from {
    opacity: 0;
    transform: scale(0.65);
  }
  to {
    opacity: 1;
    transform: none;
  }
}
.signal-axis-name {
  color: var(--muted);
  font-size: calc(11px * var(--ui-text-scale, 1));
  white-space: nowrap;
}
.signal-chart-plot {
  position: relative;
  min-width: 0;
}
canvas {
  display: block;
  width: 100%;
  max-width: 100%;
  touch-action: pan-y;
}
.signal-chart-empty {
  position: absolute;
  inset: 0 0 20px;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 13px;
  border: 1px dashed var(--line);
  border-radius: 15px;
  background: color-mix(in srgb, var(--surface-soft) 40%, transparent);
  color: var(--muted);
  font-size: calc(13px * var(--ui-text-scale, 1));
  text-align: center;
  padding: 18px;
}
.signal-chart-empty svg {
  color: var(--green);
  opacity: 0.65;
}
.signal-chart-tooltip {
  position: absolute;
  top: 25px;
  z-index: 2;
  max-width: 176px;
  min-width: 142px;
  padding: 11px 12px;
  border-radius: 11px;
  border: 1px solid var(--line);
  background: var(--surface-solid);
  box-shadow: 0 6px 22px #142c4114;
  font-variant-numeric: tabular-nums;
  pointer-events: none;
}
.signal-chart-tooltip strong {
  display: block;
  font-size: calc(12px * var(--ui-text-scale, 1));
  font-weight: 600;
  margin-bottom: 9px;
}
.signal-chart-tooltip > div {
  display: flex;
  align-items: center;
  gap: 6px;
  margin-top: 6px;
  font-size: calc(11px * var(--ui-text-scale, 1));
}
.signal-chart-tooltip b {
  margin-left: auto;
  padding-left: 8px;
  font-weight: 550;
}
.signal-chart-caption {
  margin-top: 3px;
  color: var(--muted);
  font-size: calc(11px * var(--ui-text-scale, 1));
  font-variant-numeric: tabular-nums;
  text-align: right;
}
@media (max-width: 480px) {
  .signal-chart-key {
    align-items: flex-start;
    flex-direction: column;
    gap: 0;
  }
  .signal-axis-name {
    margin-bottom: 8px;
  }
  .signal-chart-caption {
    font-size: calc(10px * var(--ui-text-scale, 1));
  }
}
</style>
