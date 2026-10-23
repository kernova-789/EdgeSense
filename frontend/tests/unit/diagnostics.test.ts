import { describe, expect, it } from "vitest";
import { createSeed } from "../../src/api/mock";
import { mockDiagnosticReports } from "../../src/diagnostics/mock";
import {
  currentDiagnosticReport,
  diagnosticFaultTypes,
} from "../../src/diagnostics/presentation";
import { sensorHealth, type Sensor } from "../../src/domain";

function fixture() {
  const snapshot = createSeed();
  snapshot.diagnosticReports = mockDiagnosticReports(
    snapshot.sensors,
    snapshot.updatedAt,
  );
  return { snapshot, sensor: snapshot.sensors[2]! };
}

describe("多类型诊断的显示边界", () => {
  it("同一测点可同时报告多种异常，正常测点不伪造故障", () => {
    const { snapshot, sensor } = fixture();
    expect(
      currentDiagnosticReport(sensor, snapshot, true)?.findings.map(
        (f) => f.code,
      ),
    ).toEqual([
      "vibration.x.high",
      "temperature.high",
      "vibration.variance.high",
    ]);
    expect(
      currentDiagnosticReport(snapshot.sensors[0]!, snapshot, true)?.state,
    ).toBe("normal");
    expect(
      snapshot.diagnosticReports?.every((report) => report.simulated),
    ).toBe(true);
  });
  it("暂停、离线、传输中断和模型不兼容不沿用旧分类", () => {
    for (const change of [
      (s: Sensor) => (s.monitoring = false),
      (s: Sensor) => (s.online = false),
      (s: Sensor) => (s.models.raw.ready = false),
    ]) {
      const { snapshot, sensor } = fixture();
      change(sensor);
      expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
    }
    const { snapshot, sensor } = fixture();
    expect(currentDiagnosticReport(sensor, snapshot, false)).toBeUndefined();
  });
  it("配置模式和采样率变化使旧报告失效", () => {
    const { snapshot, sensor } = fixture();
    sensor.mode = "raw";
    expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
    sensor.mode = "alternating";
    sensor.sampleRate = 1333.35;
    sensor.models.raw.sampleRate = sensor.sampleRate;
    expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
  });
  it("过期和远期时间戳不显示为当前结果", () => {
    const { snapshot, sensor } = fixture();
    snapshot.diagnosticReports!.find(
      (report) => report.sensorId === sensor.id,
    )!.at = new Date(Date.now() - 16000).toISOString();
    expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
    sensor.rawAt = sensor.featureAt = new Date(
      Date.now() + 60000,
    ).toISOString();
    expect(sensorHealth(sensor)).toBe("unknown");
    expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
  });
  it("一条路线的输入过期时，不把它标为有效分类来源", () => {
    const { snapshot, sensor } = fixture();
    sensor.rawAt = new Date(Date.now() - 16000).toISOString();
    expect(sensorHealth(sensor)).toBe("warning");
    expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
    const reports = mockDiagnosticReports(
      snapshot.sensors,
      new Date().toISOString(),
    );
    expect(
      reports
        .find((report) => report.sensorId === sensor.id)!
        .findings.every((finding) => !finding.sources.includes("raw")),
    ).toBe(true);
  });
  it("未知故障代码仍显示后端名称；缺少报告时保持等待而非正常", () => {
    const { snapshot, sensor } = fixture();
    const finding = snapshot.diagnosticReports![2]!.findings[0]!;
    finding.code = "bearing.future-type";
    finding.label = "新增轴承异常";
    expect(
      diagnosticFaultTypes(snapshot).find((type) => type.code === finding.code)
        ?.label,
    ).toBe("新增轴承异常");
    delete snapshot.diagnosticReports;
    expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
  });
  it("部分或矛盾的分类响应不会令页面崩溃或显示正常", () => {
    for (const malformed of [
      null,
      {},
      { state: "critical", findings: null },
      { state: "normal", findings: [null] },
    ]) {
      const { snapshot, sensor } = fixture();
      snapshot.diagnosticReports = [malformed] as any;
      expect(currentDiagnosticReport(sensor, snapshot, true)).toBeUndefined();
      expect(() => diagnosticFaultTypes(snapshot)).not.toThrow();
    }
  });
});
