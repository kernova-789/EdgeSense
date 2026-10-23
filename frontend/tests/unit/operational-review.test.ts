import { describe, expect, it } from "vitest";
import { createSeed } from "../../src/api/mock";
import {
  validateSnapshot,
  validateConnectionTest,
} from "../../src/api/validation";
import {
  sensorRuntime,
  runtimeSummary,
  runtimeMachineHealth,
} from "../../src/runtime";
import { mockDiagnosticReports } from "../../src/diagnostics/mock";
import { currentDiagnosticReport } from "../../src/diagnostics/presentation";
import {
  learningStage,
  learningRouteReady,
  type LearningJob,
} from "../../src/domain";
function fixture() {
  const d = createSeed();
  d.diagnosticReports = mockDiagnosticReports(d.sensors, d.updatedAt);
  return d;
}
describe("统一运行状态与有效结果", () => {
  it("接口未在线不等于未配置；严重结果逐级汇总", () => {
    const d = fixture();
    d.sensors[0]!.online = false;
    const summary = runtimeSummary(d);
    expect(summary.configured).toBe(3);
    expect(summary.online).toBe(2);
    expect(summary.enabled).toBe(3);
    expect(summary.valid).toBe(2);
    expect(runtimeMachineHealth(d.machines[1]!, d)).toBe("critical");
  });
  it("采集、监测和诊断独立；暂停或过期不会表示正常", () => {
    const d = fixture();
    const s = d.sensors[0]!;
    s.monitoring = false;
    expect(sensorRuntime(s, d).acquisition.key).toBe("collecting");
    expect(sensorRuntime(s, d).valid).toBe(false);
    s.monitoring = true;
    s.rawAt = s.featureAt = new Date(Date.now() - 60000).toISOString();
    expect(sensorRuntime(s, d).acquisition.key).toBe("waiting");
    expect(sensorRuntime(s, d).diagnosis.tone).toBe("unknown");
    expect(sensorRuntime(s, d).diagnosis.reason).toContain("过期");
  });
  it("采集异常或连接未知不能维持旧的正常报告", () => {
    for (const status of ["acquisition", "connection"]) {
      const d = fixture();
      Object.assign(d.sensors[0]!, {
        [status]: status === "acquisition" ? "error" : "unknown",
      });
      expect(sensorRuntime(d.sensors[0]!, d).valid).toBe(false);
    }
  });
  it("空数据可汇总；配置修订或模型不匹配拒绝旧报告", () => {
    const d = fixture();
    const s = d.sensors[0]!;
    const report = d.diagnosticReports![0]!;
    report.configRevision = "other";
    expect(currentDiagnosticReport(s, d, true)).toBeUndefined();
    report.configRevision = s.revision;
    report.modelBindings = {
      raw: { version: "other" },
      feature: { version: s.models.feature.version },
    };
    expect(currentDiagnosticReport(s, d, true)).toBeUndefined();
    d.sensors = [];
    expect(runtimeSummary(d).valid).toBe(0);
    expect(runtimeMachineHealth(d.machines[0]!, d)).toBe("unknown");
  });
});
describe("任务与服务边界", () => {
  it("任务阶段由明确字段决定，进度不会自行推断训练阶段", () => {
    const job: LearningJob = {
      id: "j",
      sensorId: "s",
      mode: "alternating",
      state: "running",
      progress: 99,
      stage: "collecting",
      sampleRate: 100,
      startedAt: new Date().toISOString(),
    };
    expect(learningStage(job)).toContain("采集");
    job.stage = undefined;
    expect(learningStage(job)).toContain("未提供");
    job.state = "failed";
    job.routeResults = {
      raw: { state: "succeeded" },
      feature: { state: "failed", error: "不足" },
    };
    expect(learningRouteReady(job, "raw")).toBe(true);
    expect(learningRouteReady(job, "feature")).toBe(false);
  });
  it("验证快照核心结构，保留未知扩展字段并允许空列表", () => {
    const d = fixture();
    Object.assign(d, { future: { value: 1 } });
    expect(validateSnapshot(d)).toBe(d);
    d.sensors = [];
    expect(validateSnapshot(d)).toBe(d);
  });
  it("拒绝缺失身份、重复 ID、非法任务、损坏模型与错误列表", () => {
    for (const mutate of [
      (d: any) => delete d.sensors[0].id,
      (d: any) => d.sensors.push(d.sensors[0]),
      (d: any) => (d.sensors[0].models.raw = null),
      (d: any) => (d.jobs = [{ id: "j", state: "???" }]),
      (d: any) => (d.alarms = {}),
      (d: any) => (d.machines[0].name = null),
      (d: any) => (d.sensors[0].rmsUnit = "unsupported-unit"),
      (d: any) => (d.sensors[0].acquisition = "???"),
    ]) {
      const d = fixture();
      mutate(d);
      expect(() => validateSnapshot(d)).toThrow("快照结构");
    }
    expect(() =>
      validateConnectionTest({ success: "true", message: "ok" }),
    ).toThrow();
  });
});

it("旧快照不能靠新传输续期，服务报告的异常现象优先于旧正常标记", () => {
  const d = fixture();
  const s = d.sensors[0]!;
  d.updatedAt = new Date(Date.now() - 60000).toISOString();
  expect(runtimeSummary(d).valid).toBe(0);
  expect(sensorRuntime(s, d).connection.key).toBe("unknown");
  d.updatedAt = new Date().toISOString();
  const r = d.diagnosticReports![0]!;
  r.state = "attention";
  r.findings = [
    {
      id: "f",
      code: "new.code",
      severity: "attention",
      summary: "异常现象",
      sources: ["raw"],
    },
  ];
  expect(sensorRuntime(s, d).diagnosis.tone).toBe("warning");
  s.monitoringState = "unavailable";
  expect(sensorRuntime(s, d).valid).toBe(false);
});
