import { routes, sensorHealth, type Sensor } from "../domain";
import type { DiagnosticFinding, DiagnosticReport } from "./types";

/** UI fixtures only: no thresholds, fault classifier or physical diagnosis. */
export function mockDiagnosticReports(
  sensors: Sensor[],
  at: string,
): DiagnosticReport[] {
  return sensors
    .filter((sensor) => sensor.type && sensor.enabled)
    .map((sensor) => {
      const health = sensorHealth(sensor, Date.parse(at));
      const active = routes(sensor.mode).filter((route) => {
        const age = Date.parse(at) - Date.parse(sensor[`${route}At`]);
        return age >= -3000 && age < 15000;
      });
      const findings: DiagnosticFinding[] =
        health !== "warning"
          ? []
          : [
              {
                id: `${sensor.id}:x-high`,
                code: "vibration.x.high",
                severity: "attention",
                summary: "X 轴振动幅度偏离已学习的正常工况。",
                sources: [...active],
                evidence: [
                  {
                    label: "异常表现",
                    value: "轴向幅度持续偏高（演示）",
                    reference: "正常工况基线",
                  },
                ],
                advice: ["查看 X 轴波形与频谱，核对负载和安装状态。"],
              },
              ...(active.includes("feature")
                ? [
                    {
                      id: `${sensor.id}:temperature-high`,
                      code: "temperature.high",
                      severity: "attention" as const,
                      summary: "温度相对正常工况基线持续升高。",
                      sources: ["feature" as const],
                      evidence: [
                        {
                          label: "异常表现",
                          value: "温升趋势偏高（演示）",
                          reference: "同工况温度基线",
                        },
                      ],
                      advice: ["检查散热、负载和环境温度，结合趋势确认。"],
                    },
                  ]
                : []),
              {
                id: `${sensor.id}:variance-high`,
                code: "vibration.variance.high",
                severity: "critical",
                summary: "振动波动明显增大，工况稳定性下降。",
                sources: [...active],
                evidence: [
                  {
                    label: "异常表现",
                    value: "波动范围扩大（演示）",
                    reference: "正常工况波动区间",
                  },
                ],
                advice: [
                  "核对工况是否变化，并查看振动趋势。",
                  "必要时申请技术支持，进一步确认异常来源。",
                ],
              },
            ];
      return {
        sensorId: sensor.id,
        at:
          active
            .map((route) => sensor[`${route}At`])
            .sort()
            .at(-1) || "",
        mode: sensor.mode,
        sampleRate: sensor.sampleRate,
        simulated: true,
        state:
          health === "normal"
            ? "normal"
            : health === "unknown"
              ? "pending"
              : findings.some((finding) => finding.severity === "critical")
                ? "critical"
                : "attention",
        findings,
      };
    });
}
