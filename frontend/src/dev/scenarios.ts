import type { Snapshot } from "../domain";
import type { SensorTelemetry } from "../telemetry/types";
export const SCENARIOS = [
  ["normal", "全部正常"],
  ["paused", "全部暂停"],
  ["offline", "部分离线"],
  ["unconfigured", "全部未配置"],
  ["empty", "空数据"],
  ["stale", "数据过期"],
  ["missing-raw", "无原始批次"],
  ["partial-features", "部分特征缺失"],
  ["incomplete", "批次不完整"],
  ["mismatch", "诊断配置不匹配"],
  ["slow", "慢响应"],
  ["timeout", "请求超时"],
  ["read-retry", "首次读取失败 / 重试成功"],
  ["save-failed", "首次保存失败 / 重试成功"],
  ["conflict", "配置修订冲突"],
  ["learning-failed", "学习失败"],
  ["learning-partial", "双路线部分成功"],
  ["cancelling", "取消处理中"],
  ["events", "恢复与查看独立"],
  ["long-records", "长名称与大量记录"],
  ["unknown-fault", "未知故障 / 严重异常"],
] as const;
export type ScenarioId = (typeof SCENARIOS)[number][0];
export function readScenario(): ScenarioId | "" {
  if (!import.meta.env.DEV || typeof location === "undefined") return "";
  const id = new URL(location.href).searchParams.get("scenario");
  return SCENARIOS.some((s) => s[0] === id) ? (id as ScenarioId) : "";
}
export const scenario = readScenario();
export function scenarioSeed(seed: Snapshot): Snapshot {
  const first = seed.sensors[0]!;
  if (scenario === "empty")
    return {
      ...seed,
      sensors: [],
      machines: [],
      tasks: [],
      jobs: [],
      alarms: [],
      operations: [],
    };
  if (scenario === "unconfigured") {
    seed.machines = [];
    seed.tasks = [];
    seed.alarms = [];
    seed.sensors.forEach((s) =>
      Object.assign(s, {
        type: "",
        enabled: false,
        monitoring: false,
        online: false,
        machineId: "",
        point: "",
      }),
    );
  }
  if (scenario === "paused")
    seed.sensors.forEach((s) => {
      s.monitoring = false;
      s.monitoringState = "paused";
    });
  if (scenario === "offline") {
    first.online = false;
    first.connection = "offline";
  }
  if (scenario === "stale")
    seed.sensors.forEach((s) => {
      s.rawAt = s.featureAt = new Date(Date.now() - 60000).toISOString();
    });
  if (scenario === "normal") {
    seed.alarms = [];
    seed.sensors.forEach((s) => {
      s.rawResult = s.featureResult = "normal";
    });
  }
  if (["learning-failed", "learning-partial", "cancelling"].includes(scenario))
    seed.jobs = [
      {
        id: "scenario-job",
        sensorId: first.id,
        mode: "alternating",
        state: scenario === "cancelling" ? "cancelling" : "failed",
        stage: "training",
        progress: 62,
        sampleRate: first.sampleRate,
        startedAt: seed.updatedAt,
        message: "模拟：特征数据质量不足，请检查正常工况与采集输入后重试。",
        retryable: true,
        routeResults: {
          raw: {
            state: scenario === "learning-partial" ? "succeeded" : "failed",
            modelId: "demo-raw-1",
          },
          feature: { state: "failed", error: "有效特征样本不足" },
        },
      },
    ];
  if (scenario === "events")
    seed.alarms = [
      {
        ...seed.alarms[0]!,
        condition: "recovered",
        recoveredAt: seed.updatedAt,
        firstAt: seed.updatedAt,
        lastAt: seed.updatedAt,
        occurrences: 3,
      },
      {
        ...seed.alarms[0]!,
        id: "event-2",
        acknowledged: true,
        condition: "active",
        title: "已查看，异常仍持续",
        severity: "critical",
      },
    ];
  if (scenario === "long-records") {
    first.name =
      "一号车间循环水系统主驱动端轴承温振声监测测点（长名称布局验证）";
    seed.operations = Array.from({ length: 200 }, (_, i) => ({
      id: `op-${i}`,
      at: seed.updatedAt,
      message: `第 ${i + 1} 条模拟操作记录：${first.name}`,
    }));
  }
  return seed;
}
export function scenarioTelemetry(value: SensorTelemetry): SensorTelemetry {
  if (
    !["missing-raw", "partial-features", "incomplete", "stale"].includes(
      scenario,
    )
  )
    return value;
  const result = structuredClone(value);
  if (scenario === "missing-raw") result.rawBatch = null;
  if (scenario === "incomplete" && result.rawBatch)
    result.rawBatch.complete = false;
  if (scenario === "partial-features")
    result.features.forEach((f) => {
      for (const key of Object.keys(f.values).slice(1)) f.values[key] = null;
    });
  if (scenario === "stale") {
    result.receivedAt = new Date(Date.now() - 60000).toISOString();
    Object.values(result.attributes).forEach((a) => (a.at = result.receivedAt));
    if (result.rawBatch) result.rawBatch.at = result.receivedAt;
    result.features.forEach((f) => (f.at = result.receivedAt));
  }
  return result;
}
