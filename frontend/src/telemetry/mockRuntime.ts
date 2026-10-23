import type { AcquisitionMode, Route, Sensor } from "../domain";
import { canMonitor, capabilities, routes } from "../domain";
import { createRecordId } from "../utils/recordId";
import {
  BAUD_RATES,
  SAMPLE_RATES,
  getFeatureDefinitions,
  getIioDefinitions,
  validateIioWrite,
} from "./iio";
import type { SensorModel } from "./iio";
import type {
  FeatureSample,
  IioOperation,
  IioValue,
  IioWriteRequest,
  RawBatch,
  SensorTelemetry,
} from "./types";

interface RuntimeBridge {
  sensor(id: string): Sensor;
  isLearning(id: string): boolean;
  audit(message: string): void;
  changed(): void;
}
interface State {
  model: SensorModel;
  revision: number;
  signature: string;
  attributes: Record<string, IioValue>;
  features: FeatureSample[];
  rawBatch: RawBatch | null;
  lastSampleAt: number;
  sequence: number;
  batches: number;
  cycleStart: number;
  rawWindow: number | null;
  lastPhase: "raw" | "feature" | null;
}
const clone = <T>(value: T): T => JSON.parse(JSON.stringify(value));
const stamp = () => new Date().toISOString();
const supportedModel = (type: string): type is SensorModel =>
  type === "xyzs" || type === "xyz";
const rawChannelsForBatch = [
  "in_accel_x",
  "in_accel_y",
  "in_accel_z",
  "in_count0_packet_sequence",
  "in_count1_sample_index",
];
const signature = (sensor: Sensor) =>
  JSON.stringify([
    sensor.type,
    sensor.enabled,
    sensor.online,
    sensor.baudRate,
    sensor.sampleRate,
    sensor.mode,
    sensor.address,
    sensor.parity,
    sensor.machineId,
    sensor.point,
  ]);

/** All values in this runtime are demonstration data. It never touches sysfs. */
export function createMockTelemetryRuntime(bridge: RuntimeBridge) {
  const states = new Map<string, State>();
  const operations = new Map<string, IioOperation>();
  const locks = new Set<string>();
  const timers = new Set<ReturnType<typeof setTimeout>>();
  const session = createRecordId();
  function assertUnlocked(id: string) {
    if (locks.has(id))
      throw new Error("该传感器有配置操作正在执行，请等待完成。");
  }
  function beginConfig(id: string) {
    assertUnlocked(id);
    locks.add(id);
    return () => locks.delete(id);
  }
  function assertLive(sensor: Sensor) {
    if (!supportedModel(sensor.type))
      throw new Error("请先选择受支持的传感器型号。");
    if (
      !capabilities.some(
        (capability) => capability.id === sensor.type && capability.available,
      )
    )
      throw new Error("当前版本尚未启用此传感器型号的 IIO 配置。");
    if (!sensor.enabled || !sensor.online)
      throw new Error("传感器已停用或离线，不能写入 IIO 配置。");
    if (bridge.isLearning(sensor.id))
      throw new Error("该传感器正在学习，请先取消学习再修改配置。");
  }
  function set(
    state: State,
    key: string,
    value: string | null,
    at = stamp(),
    error?: string,
  ) {
    if (!(key in state.attributes)) return;
    state.attributes[key] = { value, at, ...(error ? { error } : {}) };
  }
  function build(sensor: Sensor): State {
    if (!supportedModel(sensor.type))
      throw new Error("该接口尚未配置受支持的传感器型号。");
    const state: State = {
      model: sensor.type,
      revision: 1,
      signature: signature(sensor),
      attributes: {},
      features: [],
      rawBatch: null,
      lastSampleAt: 0,
      sequence: 0,
      batches: 0,
      cycleStart: Date.now(),
      rawWindow: null,
      lastPhase: null,
    };
    for (const definition of getIioDefinitions(state.model)) {
      state.attributes[definition.key] = {
        value: null,
        at: stamp(),
        error: "模拟环境未提供此属性的读回值",
      };
    }
    const defaults: Record<string, string> = {
      "feature/sensor_raw_duration_ms": "3000",
      "feature/sensor_feature_duration_ms": "3000",
      "feature/sensor_poll_mode": "adaptive",
      "feature/sensor_poll_fixed_interval_ms": "500",
      "feature/sensor_poll_min_interval_ms": "100",
      "feature/sensor_poll_max_interval_ms": "3000",
      "feature/sensor_sampling_length_index": "0",
      "feature/sensor_feature_enable": "63",
      // These are explicit initial states of the mock collection service. Writes
      // never enable a buffer as a side effect of changing another setting.
      "feature/buffer/enable": "1",
      "raw/buffer/enable": "1",
      "feature/buffer/length": "256",
      "raw/buffer/length": "4096",
      "feature/buffer/watermark": "1",
      "raw/buffer/watermark": "1",
      "feature/buffer/data_available": "0",
      "raw/buffer/data_available": "0",
      "feature/name": `ssf_mems_${state.model}`,
      "raw/name": `ssf_mems_${state.model}_raw`,
      "feature/sensor_acquisition_mode_available": "raw feature alternating",
      "feature/sensor_poll_mode_available": "fixed adaptive",
      "feature/sensor_baudrate_available": BAUD_RATES.join(" "),
      "feature/sensor_sampling_rate_index_available": SAMPLE_RATES.map(
        (_, index) => String(index),
      ).join(" "),
    };
    for (const [key, value] of Object.entries(defaults)) set(state, key, value);
    for (const key of Object.keys(state.attributes)) {
      if (key.includes("/scan_elements/") && key.endsWith("_en"))
        set(state, key, "1");
    }
    const features = getFeatureDefinitions(state.model);
    for (const [index, feature] of features.entries()) {
      const channel = feature.attribute.replace(/_raw$/, "");
      set(state, `feature/scan_elements/${channel}_index`, String(index));
      set(
        state,
        `feature/scan_elements/${channel}_type`,
        feature.key === "temp"
          ? "le:s16/16>>0"
          : feature.key === "count6_startup_flags"
            ? "le:u8/8>>0"
            : "le:u16/16>>0",
      );
      set(
        state,
        `feature/${feature.attribute.replace(/_raw$/, "_scale")}`,
        String(
          feature.unit === "°C"
            ? 10
            : feature.unit === "mm/s"
              ? 0.00001
              : feature.unit === "µm"
                ? 0.000001
                : feature.scale,
        ),
      );
    }
    set(
      state,
      "feature/scan_elements/in_timestamp_index",
      String(features.length),
    );
    set(state, "feature/scan_elements/in_timestamp_type", "le:s64/64>>0");
    const rawChannels = [
      "in_accel_x",
      "in_accel_y",
      "in_accel_z",
      "in_count0_packet_sequence",
      "in_count1_sample_index",
      "in_timestamp",
    ];
    for (const [index, channel] of rawChannels.entries()) {
      set(state, `raw/scan_elements/${channel}_index`, String(index));
      set(
        state,
        `raw/scan_elements/${channel}_type`,
        index < 3
          ? "le:s16/16>>0"
          : index === 3
            ? "le:u32/32>>0"
            : index === 4
              ? "le:u16/16>>0"
              : "le:s64/64>>0",
      );
    }
    for (const axis of ["x", "y", "z"])
      set(state, `raw/in_accel_${axis}_scale`, "0.004788403");
    sync(sensor, state);
    return state;
  }
  function sync(sensor: Sensor, state: State) {
    const at = stamp();
    set(state, "feature/sensor_baudrate", String(sensor.baudRate), at);
    set(
      state,
      "feature/sensor_sampling_rate_index",
      String((SAMPLE_RATES as readonly number[]).indexOf(sensor.sampleRate)),
      at,
    );
    set(
      state,
      "feature/sensor_sampling_frequency",
      String(sensor.sampleRate),
      at,
    );
    set(state, "feature/sensor_acquisition_mode", sensor.mode, at);
    set(
      state,
      "feature/sensor_online",
      sensor.online && sensor.enabled ? "1" : "0",
      at,
    );
    const pollMode = state.attributes["feature/sensor_poll_mode"]?.value;
    set(
      state,
      "feature/sensor_poll_interval_ms",
      pollMode === "fixed"
        ? state.attributes["feature/sensor_poll_fixed_interval_ms"]?.value ||
            null
        : state.attributes["feature/sensor_poll_min_interval_ms"]?.value ||
            null,
      at,
    );
    if (sensor.mode === "feature") state.rawBatch = null;
    if (sensor.mode === "raw") state.features = [];
    if (state.attributes["raw/buffer/enable"]?.value !== "1")
      state.rawBatch = null;
    if (
      rawChannelsForBatch.some(
        (channel) =>
          state.attributes[`raw/scan_elements/${channel}_en`]?.value !== "1",
      )
    )
      state.rawBatch = null;
    if (state.attributes["feature/buffer/enable"]?.value !== "1")
      state.features = [];
    if (!sensor.enabled || !sensor.online) {
      state.features = [];
      state.rawBatch = null;
      for (const definition of getFeatureDefinitions(state.model)) {
        set(
          state,
          `feature/${definition.attribute}`,
          null,
          at,
          "传感器已停用或离线",
        );
      }
    }
  }
  function ensure(sensor: Sensor) {
    let state = states.get(sensor.id);
    if (!state || state.model !== sensor.type) {
      state = build(sensor);
      states.set(sensor.id, state);
    } else if (state.signature !== signature(sensor)) {
      state.revision++;
      state.signature = signature(sensor);
      state.features = [];
      state.rawBatch = null;
      state.lastSampleAt = 0;
      state.cycleStart = Date.now();
      state.rawWindow = null;
      state.lastPhase = null;
      sync(sensor, state);
    }
    return state;
  }
  const revision = (sensorId: string, state: State) =>
    `${session}:${sensorId}:${state.revision}`;
  function currentPhase(sensor: Sensor, state: State) {
    if (sensor.mode !== "alternating") return sensor.mode;
    const rawDuration = Number(
      state.attributes["feature/sensor_raw_duration_ms"]?.value || 3000,
    );
    const featureDuration = Number(
      state.attributes["feature/sensor_feature_duration_ms"]?.value || 3000,
    );
    // The driver starts a newly selected alternating cycle with a feature window.
    return (Date.now() - state.cycleStart) % (rawDuration + featureDuration) <
      featureDuration
      ? "feature"
      : "raw";
  }
  function phase(id: string) {
    const sensor = bridge.sensor(id);
    const state = ensure(sensor);
    sensor.phase = currentPhase(sensor, state);
    return sensor.phase;
  }
  /** Current AI routes require their complete known input schema, not partial scans. */
  function acquisitionAvailable(id: string, route: Route) {
    const sensor = bridge.sensor(id);
    if (
      !sensor.enabled ||
      !sensor.online ||
      !supportedModel(sensor.type) ||
      !capabilities.some(
        (capability) => capability.id === sensor.type && capability.available,
      ) ||
      !routes(sensor.mode).includes(route)
    )
      return false;
    const state = ensure(sensor);
    if (state.attributes[`${route}/buffer/enable`]?.value !== "1") return false;
    if (route === "raw")
      return rawChannelsForBatch.every(
        (channel) =>
          state.attributes[`raw/scan_elements/${channel}_en`]?.value === "1",
      );
    if (
      state.model === "xyzs" &&
      state.attributes["feature/sensor_feature_enable"]?.value !== "63"
    )
      return false;
    return getFeatureDefinitions(state.model).every(
      (feature) =>
        state.attributes[
          `feature/scan_elements/${feature.attribute.replace(/_raw$/, "")}_en`
        ]?.value === "1",
    );
  }
  function featureValue(
    unit: string,
    index: number,
    phase: number,
    sensor: Sensor,
  ) {
    const variation = Math.sin(phase / 6 + index * 0.7);
    if (unit === "°C")
      return +((sensor.temperature ?? 0) + variation * 0.3).toFixed(2);
    if (unit === "dB") return +((sensor.sound ?? 0) + variation * 0.4).toFixed(2);
    if (unit === "%") return +(42 + variation * 3).toFixed(2);
    if (unit === "mm/s")
      return +(1.4 + (index % 3) * 0.4 + variation * 0.15).toFixed(3);
    if (unit === "Hz")
      return +(82 + (index % 3) * 12 + variation * 2).toFixed(2);
    if (unit === "m/s²")
      return +(
        ((sensor.rms ?? 0) * (1 + (index % 3) * 0.25) + variation * 0.08) *
        9.80665
      ).toFixed(3);
    if (unit === "µm") return Math.round(14 + variation * 3 + (index % 4));
    return +(2 + (index % 4) * 0.5 + variation * 0.1).toFixed(3);
  }
  function collect(sensor: Sensor, state: State) {
    if (!sensor.enabled || !sensor.online) return;
    const time = Date.now();
    const phase = currentPhase(sensor, state);
    sensor.phase = phase;
    if (phase !== state.lastPhase) {
      state.lastSampleAt = 0;
      state.lastPhase = phase;
    }
    const rawDuration = Number(
      state.attributes["feature/sensor_raw_duration_ms"]?.value || 3000,
    );
    const featureDuration =
      sensor.mode === "alternating"
        ? Number(
            state.attributes["feature/sensor_feature_duration_ms"]?.value ||
              3000,
          )
        : 0;
    const rawWindow = Math.floor(
      (time - state.cycleStart) / (rawDuration + featureDuration),
    );
    if (phase === "raw" && rawWindow !== state.rawWindow) {
      state.rawWindow = rawWindow;
      state.batches = 0;
      state.lastSampleAt = 0;
      state.rawBatch = null;
    }
    if (state.lastSampleAt && time - state.lastSampleAt < 1000) return;
    state.lastSampleAt = time;
    state.sequence++;
    const at = new Date(time).toISOString();
    if (
      phase === "feature" &&
      state.attributes["feature/buffer/enable"]?.value === "1"
    ) {
      const values: Record<string, number | null> = {};
      getFeatureDefinitions(state.model).forEach((definition, index) => {
        const bit = definition.key.includes("high_freq")
          ? 32 >> ["x", "y", "z"].indexOf(definition.axis!)
          : definition.key.includes("low_freq")
            ? 4 >> ["x", "y", "z"].indexOf(definition.axis!)
            : 0;
        const mask = Number(
          state.attributes["feature/sensor_feature_enable"]?.value ?? "63",
        );
        const scanned =
          state.attributes[
            `feature/scan_elements/${definition.attribute.replace(/_raw$/, "")}_en`
          ]?.value === "1";
        let value =
          !scanned || (bit && !(mask & bit))
            ? null
            : definition.key === "count6_startup_flags"
              ? 7
              : featureValue(definition.unit, index, state.sequence, sensor);
        if (value !== null && definition.unit === "m/s²") {
          const axisIndex = ["x", "y", "z"].indexOf(definition.axis!);
          const rms = (sensor.rms ?? 0) * (1 - axisIndex * 0.16) * 9.80665;
          value = +(
            rms *
            (definition.key.endsWith("peak_to_peak")
              ? 2 * Math.SQRT2
              : definition.key.endsWith("peak")
                ? Math.SQRT2
                : definition.key.includes("high_freq")
                  ? 0.16
                  : 1)
          ).toFixed(4);
        }
        values[definition.key] = value;
        set(
          state,
          `feature/${definition.attribute}`,
          value === null ? null : String(Math.round(value / definition.scale)),
          at,
          value === null ? "此特征的计算或扫描通道已关闭" : undefined,
        );
      });
      state.features.push({ at, values });
      if (state.features.length > 120)
        state.features.splice(0, state.features.length - 120);
    } else if (
      phase === "raw" &&
      state.attributes["raw/buffer/enable"]?.value === "1" &&
      rawChannelsForBatch.every(
        (channel) =>
          state.attributes[`raw/scan_elements/${channel}_en`]?.value === "1",
      )
    ) {
      const axes = { x: [] as number[], y: [] as number[], z: [] as number[] };
      const sensorIndex = Number(sensor.id.match(/\d+/)?.[0] || 1);
      for (const [axisIndex, axis] of (["x", "y", "z"] as const).entries()) {
        const frequency = 80 + sensorIndex * 7 + axisIndex * 15;
        for (let index = 0; index < 1024; index++) {
          const seconds = index / sensor.sampleRate;
          const value =
            ((sensor.rms ?? 0) *
              (1 - axisIndex * 0.16) *
              Math.SQRT2 *
              Math.sin(2 * Math.PI * frequency * seconds + state.sequence / 8) +
              0.16 *
                Math.sin(2 * Math.PI * frequency * 2 * seconds + axisIndex) +
              0.03 * Math.sin(2 * Math.PI * 631 * seconds + state.sequence)) *
            9.80665;
          axes[axis].push(+value.toFixed(6));
        }
      }
      state.batches++;
      state.rawBatch = {
        id: `${sensor.id}-${createRecordId()}`,
        at,
        sampleRate: sensor.sampleRate,
        expectedSamples: 1024,
        complete: true,
        unit: "m/s²",
        axes,
        quality: {
          sequenceGaps: 0,
          crcErrors: 0,
          bufferDrops: 0,
          ignoredBytes: 0,
          drainSequenceGaps: 0,
          drainCrcErrors: 0,
        },
      };
    }
    set(state, "raw/raw_active", phase === "raw" ? "1" : "0", at);
    set(state, "raw/raw_batches", String(state.batches), at);
    set(state, "raw/raw_packets", String(state.batches * 16), at);
    set(state, "raw/raw_batch_samples", state.rawBatch ? "1024" : "0", at);
    set(state, "raw/raw_batch_packets", state.rawBatch ? "16" : "0", at);
    set(state, "raw/raw_publishing", phase === "raw" ? "1" : "0", at);
    set(state, "raw/raw_link_mode", phase === "raw" ? "2" : "0", at);
    for (const key of [
      "raw_sequence_gaps",
      "raw_crc_errors",
      "raw_buffer_drops",
      "raw_ignored_bytes",
      "raw_drain_sequence_gaps",
      "raw_drain_crc_errors",
    ])
      set(state, `raw/${key}`, "0", at);
  }
  function refreshReadbacks(sensor: Sensor, state: State) {
    const at = stamp();
    const live = sensor.enabled && sensor.online;
    const phase = currentPhase(sensor, state);
    const latestFeature = state.features.at(-1);
    const readableFeature = live && phase === "feature" && !!latestFeature;
    set(
      state,
      "feature/sensor_sample_age_ms",
      readableFeature
        ? String(Math.max(0, Date.now() - new Date(latestFeature.at).getTime()))
        : null,
      at,
      readableFeature
        ? undefined
        : "ENODATA：当前无可读的完整特征缓存；图表历史不代表此时可读取特征",
    );
    if (!readableFeature) {
      for (const definition of getFeatureDefinitions(state.model))
        set(
          state,
          `feature/${definition.attribute}`,
          null,
          at,
          "ENODATA：原始窗口、缓冲区停用或离线时不提供当前特征编码",
        );
    }
    const hasRawFrequency =
      live && (phase === "raw" || state.rawWindow !== null || !!state.rawBatch);
    set(
      state,
      "raw/raw_sampling_frequency",
      hasRawFrequency
        ? String(state.rawBatch?.sampleRate ?? sensor.sampleRate)
        : null,
      at,
      hasRawFrequency ? undefined : "ENODATA：尚无有效原始采集活动或数据包",
    );
    if (!live) {
      set(state, "raw/raw_active", "0", at);
      set(state, "raw/raw_publishing", "0", at);
      set(state, "raw/raw_link_mode", "0", at);
    }
  }
  function telemetry(id: string): SensorTelemetry {
    const sensor = bridge.sensor(id);
    const state = ensure(sensor);
    sync(sensor, state);
    collect(sensor, state);
    refreshReadbacks(sensor, state);
    return clone({
      sensorId: id,
      source: "mock",
      model: state.model,
      revision: revision(id, state),
      receivedAt: stamp(),
      mapping: {
        featureDevice: null,
        rawDevice: null,
        featureName: `ssf_mems_${state.model}`,
        rawName: `ssf_mems_${state.model}_raw`,
      },
      attributes: state.attributes,
      features: state.features,
      rawBatch: state.rawBatch,
    });
  }
  function writeError(sensor: Sensor, request: IioWriteRequest, state: State) {
    assertLive(sensor);
    if (request.expectedRevision !== revision(sensor.id, state))
      throw new Error("配置版本已变化，请刷新传感器状态后再试。");
    if (
      request.key === "feature/sensor_acquisition_mode" &&
      sensor.parity !== "none" &&
      request.value.trim() !== "feature"
    )
      throw new Error("当前驱动在奇偶校验模式下只支持特征采集。");
    if (request.key.endsWith("/sensor_firmware_update"))
      throw new Error("尚未接入可信固件上传与校验，不能执行固件更新。");
    const definition = getIioDefinitions(state.model).find(
      (entry) => entry.key === request.key,
    );
    if (!definition) throw new Error("此 IIO 属性不在当前型号的允许列表中。");
    const error = validateIioWrite(
      definition,
      request.value,
      Object.fromEntries(
        Object.entries(state.attributes).map(([key, value]) => [
          key,
          value.value,
        ]),
      ),
    );
    if (error) throw new Error(error);
  }
  function apply(sensor: Sensor, state: State, request: IioWriteRequest) {
    if (request.key === "feature/sensor_baudrate")
      sensor.baudRate = Number(request.value);
    if (request.key === "feature/sensor_sampling_rate_index")
      sensor.sampleRate = SAMPLE_RATES[Number(request.value)]!;
    if (request.key === "feature/sensor_acquisition_mode") {
      sensor.mode = request.value.trim() as AcquisitionMode;
      sensor.phase = sensor.mode === "alternating" ? "raw" : sensor.mode;
    }
    set(state, request.key, request.value.trim());
    if (!canMonitor(sensor)) sensor.monitoring = false;
    state.revision++;
    state.signature = signature(sensor);
    if (
      [
        "feature/sensor_baudrate",
        "feature/sensor_sampling_rate_index",
        "feature/sensor_acquisition_mode",
      ].includes(request.key)
    ) {
      state.rawBatch = null;
      state.features = [];
      state.lastSampleAt = 0;
      state.cycleStart = Date.now();
      state.rawWindow = null;
      state.lastPhase = null;
      sensor.rawAt = "";
      sensor.featureAt = "";
    }
    if (
      [
        "feature/sensor_raw_duration_ms",
        "feature/sensor_feature_duration_ms",
      ].includes(request.key)
    ) {
      state.cycleStart = Date.now();
      state.lastSampleAt = 0;
      state.rawWindow = null;
      state.lastPhase = null;
    }
    if (
      request.key.includes("/scan_elements/") &&
      request.key.endsWith("_en")
    ) {
      if (request.key.startsWith("feature/")) state.features = [];
      else state.rawBatch = null;
      state.lastSampleAt = 0;
    }
    if (
      request.key === "feature/sensor_feature_enable" ||
      request.key.includes("/scan_elements/") ||
      (request.key.endsWith("/buffer/enable") && request.value.trim() === "0")
    ) {
      // Input selection changed. The current model has no declaration of a
      // compatible partial-feature schema, so require explicit re-enabling.
      sensor.monitoring = false;
      sensor.rawAt = "";
      sensor.featureAt = "";
      sensor.rawResult = "unknown";
      sensor.featureResult = "unknown";
    }
    sync(sensor, state);
  }
  function write(id: string, request: IioWriteRequest): IioOperation {
    const sensor = bridge.sensor(id);
    const state = ensure(sensor);
    try {
      assertUnlocked(id);
      writeError(sensor, request, state);
    } catch (error) {
      bridge.audit(
        `${sensor.port} IIO 写入被拒绝：${request.key}（${error instanceof Error ? error.message : String(error)}）`,
      );
      bridge.changed();
      throw error;
    }
    const operation: IioOperation = {
      id: createRecordId(),
      sensorId: id,
      key: request.key,
      value: request.value,
      state: "running",
      message: "模拟配置操作正在执行，尚未提交。",
      submittedAt: stamp(),
    };
    operations.set(operation.id, operation);
    locks.add(id);
    bridge.audit(`${sensor.port} 已提交 IIO 配置：${request.key}`);
    bridge.changed();
    const timer = setTimeout(() => {
      timers.delete(timer);
      try {
        const current = bridge.sensor(id);
        const currentState = ensure(current);
        writeError(current, request, currentState);
        apply(current, currentState, request);
        operation.state = "succeeded";
        operation.message = "模拟配置已写入并完成读回校验。";
        operation.result = telemetry(id);
        bridge.audit(
          `${current.port} IIO 配置成功：${request.key} = ${request.value}`,
        );
      } catch (error) {
        operation.state = "failed";
        operation.error =
          error instanceof Error ? error.message : String(error);
        operation.message = "配置操作失败，未提交新值。";
        bridge.audit(
          `${sensor.port} IIO 配置失败：${request.key}（${operation.error}）`,
        );
      } finally {
        operation.finishedAt = stamp();
        locks.delete(id);
        bridge.changed();
      }
    }, 600);
    timers.add(timer);
    if (operations.size > 100) {
      for (const [operationId, value] of operations) {
        if (value.state === "succeeded" || value.state === "failed")
          operations.delete(operationId);
        if (operations.size <= 100) break;
      }
    }
    return clone(operation);
  }
  function operation(sensorId: string, id: string) {
    const value = operations.get(id);
    if (!value || value.sensorId !== sensorId)
      throw new Error("找不到该传感器的配置操作。");
    return clone(value);
  }
  function invalidate(id: string) {
    const sensor = bridge.sensor(id);
    const state = states.get(id);
    if (state && supportedModel(sensor.type)) {
      state.revision++;
      state.signature = "";
      state.features = [];
      state.rawBatch = null;
    } else states.delete(id);
  }
  function reset() {
    for (const timer of timers) clearTimeout(timer);
    timers.clear();
    states.clear();
    locks.clear();
    operations.clear();
  }
  return {
    telemetry,
    write,
    operation,
    phase,
    acquisitionAvailable,
    assertUnlocked,
    beginConfig,
    invalidate,
    reset,
  };
}
