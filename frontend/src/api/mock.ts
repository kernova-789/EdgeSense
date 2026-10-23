import { scenario, scenarioSeed, scenarioTelemetry } from "../dev/scenarios";
import {
  activeLearning,
  learningRouteReady,
  canMonitor,
  capabilities,
  isModelCompatible,
  routes,
  validateConfig,
} from "../domain";
import type { AcquisitionMode, Sensor, Snapshot } from "../domain";
import type { EdgeApi } from "./types";
import { createRecordId as uid } from "../utils/recordId";
import { createMockTelemetryRuntime } from "../telemetry/mockRuntime";
import { mockDiagnosticReports } from "../diagnostics/mock";

import {
  submitMockSupport,
  readMockSupport,
  mockDeviceIdentity,
  currentMockSupport,
  decideMockRemote,
  stopMockSupport,
} from "../support/mock";

const STORAGE_KEY = "edgesense-demo-v1";
const now = () => new Date().toISOString();
const clone = <T>(v: T): T => JSON.parse(JSON.stringify(v));
const wait = (ms = 450) => new Promise((resolve) => setTimeout(resolve, ms));
function readDelay(signal?: AbortSignal) {
  return new Promise<void>((resolve, reject) => {
    if (signal?.aborted) {
      reject(signal.reason || new DOMException("Cancelled", "AbortError"));
      return;
    }
    const cleanup = () => signal?.removeEventListener("abort", abort);
    const timer = setTimeout(() => {
      cleanup();
      resolve();
    }, 40);
    const abort = () => {
      clearTimeout(timer);
      cleanup();
      reject(signal?.reason || new DOMException("Cancelled", "AbortError"));
    };
    signal?.addEventListener("abort", abort, { once: true });
  });
}
function makeSensor(
  index: number,
  name: string,
  machineId: string,
  point: string,
  mode: AcquisitionMode,
): Sensor {
  return {
    id: `sensor-${index}`,
    revision: "1",
    port: `RS485-${index}`,
    name,
    type: index === 4 ? "" : "xyzs",
    machineId,
    point,
    enabled: index !== 4,
    baudRate: 115200,
    sampleRate: 5333.4,
    mode,
    address: 1,
    parity: "none",
    online: index !== 4,
    monitoring: index !== 4,
    monitoringState: index === 4 ? "disabled" : "enabled",
    phase: mode === "feature" ? "feature" : "raw",
    temperature: 38.4 + index * 2.1,
    rms: index === 3 ? 3.42 : 1.1 + index * 0.22,
    sound: 46.2 + index * 2.4,
    rawResult: index === 3 ? "warning" : "normal",
    featureResult: index === 3 ? "warning" : "normal",
    rawAt: now(),
    featureAt: now(),
    models: {
      raw: {
        source: "generic",
        version: "1.0",
        ready: true,
        sampleRate: 5333.4,
      },
      feature: { source: "generic", version: "1.0", ready: true },
    },
  };
}
export function createSeed(): Snapshot {
  return {
    sensors: [
      makeSensor(1, "驱动端轴承", "machine-1", "驱动端", "alternating"),
      makeSensor(2, "非驱动端轴承", "machine-1", "非驱动端", "feature"),
      makeSensor(3, "电机主轴", "machine-2", "主轴", "alternating"),
      makeSensor(4, "待配置接口", "", "", "raw"),
    ],
    machines: [
      {
        id: "machine-1",
        name: "循环水泵 01",
        kind: "离心水泵",
        location: "一号车间 · 循环水系统",
      },
      {
        id: "machine-2",
        name: "驱动电机 02",
        kind: "驱动电机",
        location: "一号车间 · 传动系统",
      },
    ],
    tasks: [
      {
        id: "task-1",
        name: "循环水泵综合监测",
        machineId: "machine-1",
        sensorIds: ["sensor-1", "sensor-2"],
        strategy: "aggregate",
        enabled: true,
      },
    ],
    jobs: [],
    alarms: [
      {
        id: "alarm-1",
        sensorId: "sensor-3",
        title: "电机主轴振动偏离正常基线",
        source: "AI 异常检测",
        at: now(),
        acknowledged: false,
        condition: "active",
        severity: "warning",
        occurrences: 1,
        detail:
          "演示事件：振动有效值高于正常工况基线。请查看测点趋势，检查机器运行工况。此结果不代表具体故障类型。",
      },
    ],
    operations: [
      { id: uid(), at: now(), message: "演示环境已就绪，所有数据均为模拟数据" },
    ],
    capabilities: clone(capabilities),
    updatedAt: now(),
    jointAvailable: false,
  };
}
function read(): Snapshot {
  try {
    const saved = localStorage.getItem(STORAGE_KEY);
    if (saved) {
      const parsed = JSON.parse(saved) as Snapshot;
      if (
        parsed.sensors?.length === 4 &&
        Array.isArray(parsed.operations) &&
        Array.isArray(parsed.tasks)
      ) {
        parsed.capabilities = clone(capabilities);
        parsed.jobs = parsed.jobs.map((j) =>
          activeLearning(j)
            ? {
                ...j,
                state: "cancelled",
                message: "刷新后模拟任务已结束；原模型保留。",
              }
            : j,
        );
        parsed.sensors.forEach((s) => {
          s.rawAt = "";
          s.featureAt = "";
        });
        return parsed;
      }
    }
  } catch {
    /* A clean demo can run even if storage is unavailable. */
  }
  return createSeed();
}
let data = scenario ? scenarioSeed(createSeed()) : read();
let snapshotReads = 0;
let saveAttempts = 0;
let tickIndex = 0;
function persist() {
  if (scenario) return;
  try {
    localStorage.setItem(STORAGE_KEY, JSON.stringify(data));
  } catch {
    /* Session-only fallback. */
  }
}
function result(save = true) {
  data.updatedAt = now();
  if (save) persist();
  const snapshot = clone(data);
  snapshot.diagnosticReports = mockDiagnosticReports(
    snapshot.sensors,
    snapshot.updatedAt,
  );
  if (scenario === "mismatch")
    snapshot.diagnosticReports.forEach((r) => (r.sampleRate += 1));
  if (scenario === "unknown-fault") {
    const r = snapshot.diagnosticReports.find((r) => r.findings.length);
    if (r) {
      r.findings[0]!.code = "future.unknown.class";
      r.findings[0]!.label = "暂不能分类的异常";
      r.findings[0]!.suspectedCauses = [];
      r.findings[0]!.limitations = ["缺少工况资料，暂不能确定机械故障原因。"];
    }
  }
  return snapshot;
}
function log(message: string) {
  data.operations.unshift({ id: uid(), at: now(), message });
  data.operations = data.operations.slice(0, 100);
}
function sensor(id: string) {
  const s = data.sensors.find((x) => x.id === id);
  if (!s) throw new Error("找不到传感器。");
  return s;
}
function requireIdle(id: string) {
  if (data.jobs.some((j) => j.sensorId === id && activeLearning(j)))
    throw new Error("该传感器正在学习，请先取消学习再修改配置。");
}
function tick() {
  if (scenario === "stale" || scenario === "cancelling") return result(false);
  let completed = false;
  tickIndex++;
  data.sensors.forEach((s, i) => {
    for (const route of ["raw", "feature"] as const) {
      if (!telemetryRuntime.acquisitionAvailable(s.id, route)) {
        s[`${route}At`] = "";
        s[`${route}Result`] = "unknown";
      }
    }
    if (
      !s.online ||
      !s.enabled ||
      !s.type ||
      !data.capabilities.some(
        (capability) => capability.id === s.type && capability.available,
      )
    )
      return;
    s.phase = telemetryRuntime.phase(s.id);
    if (!telemetryRuntime.acquisitionAvailable(s.id, s.phase)) return;
    if (s.phase === "feature") {
      s.temperature = +(
        38.4 +
        (i + 1) * 2.1 +
        Math.sin(tickIndex / 9 + i) * 0.3
      ).toFixed(1);
      s.sound = +(48.6 + i * 2.4 + Math.sin(tickIndex / 6) * 0.5).toFixed(1);
    }
    s.rms = +(
      (i === 2 ? 3.42 : 1.32 + i * 0.22) +
      Math.sin(tickIndex / 3 + i) * 0.08
    ).toFixed(2);
    s[`${s.phase}At`] = now();
    s[`${s.phase}Result`] =
      s.monitoring && isModelCompatible(s, s.phase)
        ? i === 2 && scenario !== "normal"
          ? "warning"
          : "normal"
        : "unknown";
  });
  data.jobs
    .filter((j) => j.state === "cancelling")
    .forEach((j) => {
      j.state = "cancelled";
      j.message = "服务已确认取消，原有模型继续保留。";
      completed = true;
    });
  data.jobs
    .filter((j) => j.state === "queued")
    .forEach((j) => {
      j.state = "running";
      j.stage = "collecting";
    });
  data.jobs
    .filter((j) => j.state === "running")
    .forEach((job) => {
      job.progress = Math.min(100, job.progress + 4);
      job.stage =
        job.progress < 35
          ? "collecting"
          : job.progress < 55
            ? "quality"
            : job.progress < 88
              ? "training"
              : "evaluating";
      if (job.progress === 100) {
        job.state = "completed";
        job.stage = "finished";
        job.routeResults = Object.fromEntries(
          routes(job.mode).map((r) => [
            r,
            { state: "succeeded", modelId: `demo-${job.id}-${r}` },
          ]),
        );
        completed = true;
        log(`${sensor(job.sensorId).name} 正常工况学习完成，待启用专用模型`);
      }
    });
  // Live readings have no value after a refresh. Avoid synchronous storage
  // writes on every status tick; user changes and completed jobs still persist.
  return result(completed);
}
const telemetryRuntime = createMockTelemetryRuntime({
  sensor,
  isLearning: (id) =>
    data.jobs.some((job) => job.sensorId === id && activeLearning(job)),
  audit: log,
  changed: () => {
    result();
  },
});
export const mockApi: EdgeApi = {
  deviceIdentity: async () => ({ ...mockDeviceIdentity }),
  currentSupport: currentMockSupport,
  decideRemote: decideMockRemote,
  stopSupport: stopMockSupport,
  submitSupport: submitMockSupport,
  supportTicket: readMockSupport,
  async telemetry(id, signal) {
    await readDelay(signal);
    return scenarioTelemetry(telemetryRuntime.telemetry(id));
  },
  async writeIio(id, request, signal) {
    await readDelay(signal);
    return telemetryRuntime.write(id, request);
  },
  async iioOperation(id, operationId, signal) {
    await readDelay(signal);
    return telemetryRuntime.operation(id, operationId);
  },
  async snapshot() {
    snapshotReads++;
    await wait(scenario === "slow" ? 2500 : 150);
    if (scenario === "timeout")
      throw new Error("模拟请求超时，请切换开发场景后重试。");
    if (scenario === "read-retry" && snapshotReads === 1)
      throw new Error("模拟读取失败，请点击重试。");
    return result();
  },
  async saveSensor(config) {
    saveAttempts++;
    if (scenario === "save-failed" && saveAttempts === 1)
      throw new Error("模拟保存失败，输入已保留，请重试。");
    if (scenario === "conflict" && saveAttempts === 1) {
      const current = sensor(config.id);
      current.revision = String(Number(current.revision || 0) + 1);
      throw new Error(
        "配置修订冲突：其他客户端已修改，请刷新读回后核对输入再保存。",
      );
    }
    if (
      config.revision !== undefined &&
      config.revision !== sensor(config.id).revision
    )
      throw new Error("配置修订冲突，请先刷新并核对当前配置。");
    const error = validateConfig(config);
    if (error) throw new Error(error);
    requireIdle(config.id);
    const unlock = telemetryRuntime.beginConfig(config.id);
    try {
      await wait(850);
      requireIdle(config.id);
      const s = sensor(config.id);
      const changedIdentity =
        s.type !== config.type ||
        s.machineId !== config.machineId ||
        s.point !== config.point;
      const changedMachine = s.machineId !== config.machineId;
      const changedRate = s.sampleRate !== config.sampleRate;
      Object.assign(s, clone(config), {
        revision: String(Number(s.revision || 0) + 1),
        online: config.enabled,
        rawAt: "",
        featureAt: "",
      });
      if (changedIdentity) {
        for (const r of ["raw", "feature"] as const)
          s.models[r] = {
            source: "generic",
            version: "1.0",
            ready: true,
            ...(r === "raw" ? { sampleRate: 5333.4 } : {}),
          };
        data.jobs = data.jobs.filter((j) => j.sensorId !== s.id);
      }
      if (changedIdentity || changedRate || !canMonitor(s))
        s.monitoring = false;
      if (changedMachine)
        data.tasks.forEach((task) => {
          task.sensorIds = task.sensorIds.filter((id) => id !== s.id);
          if (!task.sensorIds.length) task.enabled = false;
        });
      log(`${s.port} 配置已保存并完成模拟通信验证`);
      telemetryRuntime.invalidate(s.id);
      return result();
    } finally {
      unlock();
    }
  },
  async testConnection(config) {
    const error = validateConfig(config);
    if (error) throw new Error(error);
    await wait(700);
    return {
      success: config.enabled,
      message: config.enabled
        ? "模拟通信成功，当前参数可用。真实硬件将在后端接入后验证。"
        : "接口已停用，请先启用接口。",
    };
  },
  async setMonitoring(id, enabled) {
    const s = sensor(id);
    if (enabled && !canMonitor(s))
      throw new Error("接口、连接或模型尚未就绪。请检查两条路线的模型兼容性。");
    if (
      enabled &&
      !routes(s.mode).every((route) =>
        telemetryRuntime.acquisitionAvailable(id, route),
      )
    )
      throw new Error(
        "监测所需的 IIO 缓冲区、完整扫描通道或特征计算尚未启用，请先恢复采集输入。",
      );
    s.monitoring = enabled;
    s.monitoringState = enabled ? "enabled" : "paused";
    log(`${s.name} ${enabled ? "已启用" : "已暂停"}监测`);
    return result();
  },
  async startLearning(id, mode) {
    const s = sensor(id);
    requireIdle(id);
    telemetryRuntime.assertUnlocked(id);
    if (!s.enabled || !s.online) throw new Error("请先连接并启用传感器。");
    if (mode !== s.mode)
      throw new Error("学习模式必须与当前采集模式一致，请先保存采集配置。");
    if (
      !routes(mode).every((route) =>
        telemetryRuntime.acquisitionAvailable(id, route),
      )
    )
      throw new Error(
        "学习所需的 IIO 缓冲区、完整扫描通道或特征计算尚未启用，请先恢复采集输入。",
      );
    data.jobs.unshift({
      id: uid(),
      sensorId: id,
      mode,
      state: "queued",
      stage: "queued",
      progress: 0,
      startedAt: now(),
      sampleRate: s.sampleRate,
    });
    log(`${s.name} 开始学习正常工况`);
    return result();
  },
  async cancelLearning(id) {
    const job = data.jobs.find((x) => x.id === id);
    if (!job || !activeLearning(job)) throw new Error("该学习任务已结束。");
    job.state = "cancelling";
    log("取消请求已受理，等待任务结束确认；原有模型保留");
    return result();
  },
  async selectModel(id, route, source) {
    const s = sensor(id);
    if (source === "dedicated") {
      const job = data.jobs.find(
        (j) =>
          j.sensorId === id &&
          learningRouteReady(j, route) &&
          (route !== "raw" || j.sampleRate === s.sampleRate),
      );
      if (!job)
        throw new Error("尚无匹配当前配置的专用模型，请先完成正常工况学习。");
      s.models[route] = {
        source,
        version: "1.1",
        ready: true,
        learnedAt: now(),
        ...(route === "raw" ? { sampleRate: job.sampleRate } : {}),
      };
    } else {
      s.models[route] = {
        source,
        version: "1.0",
        ready: true,
        ...(route === "raw" ? { sampleRate: 5333.4 } : {}),
      };
    }
    if (!canMonitor(s)) s.monitoring = false;
    s[`${route}At`] = "";
    log(`${s.name} 已切换${route === "raw" ? "原始振动" : "特征"}模型`);
    return result();
  },
  async saveMachine(machine) {
    if (!machine.name.trim()) throw new Error("请填写机器名称。");
    const existing = data.machines.find((m) => m.id === machine.id);
    if (existing) Object.assign(existing, clone(machine));
    else data.machines.push({ ...clone(machine), id: uid() });
    log(`已保存机器：${machine.name}`);
    return result();
  },
  async saveTask(task) {
    if (task.strategy === "joint" && !data.jointAvailable)
      throw new Error("联合模型等待 C++ 后端支持。");
    if (!task.name.trim() || !task.sensorIds.length)
      throw new Error("请填写任务名称并选择至少一个测点。");
    if (!task.sensorIds.every((id) => sensor(id).machineId === task.machineId))
      throw new Error("所选测点必须属于当前机器。");
    const existing = data.tasks.find((t) => t.id === task.id);
    if (existing) Object.assign(existing, clone(task));
    else data.tasks.push({ ...clone(task), id: uid() });
    log(`已保存诊断任务：${task.name}`);
    return result();
  },
  async acknowledgeAlarm(id) {
    const a = data.alarms.find((x) => x.id === id);
    if (a) {
      a.acknowledged = true;
      log(`已确认告警：${a.title}`);
    }
    return result();
  },
  async resetDemo() {
    telemetryRuntime.reset();
    data = scenario ? scenarioSeed(createSeed()) : createSeed();
    return result();
  },
  subscribe(onData, onError) {
    const timer = window.setInterval(() => {
      try {
        onData(tick());
      } catch (e) {
        onError(e);
      }
    }, 1200);
    return () => clearInterval(timer);
  },
};
