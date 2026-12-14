import { describe, expect, it } from "vitest";
import { mockClient } from "../../src/api/mock";
import { motorStatus } from "../../src/utils/motorStatus";

describe("电机状态汇总", () => {
  async function example() {
    const data = await mockClient.snapshot();
    const machine = data.machines[0];
    const work = (await mockClient.monitoringState()).work.find(w => w.machineId === machine.id)!;
    const sensor = data.sensors.find(s => s.machineId === machine.id)!;
    return { data, machine, sensor, work, state: () => motorStatus(machine, data, work, false) };
  }

  it("失联、过期、缺少有效分区及未绑定时不显示正常", async () => {
    const { data, machine, sensor, work, state } = await example();
    expect(state().status).toBe("normal");
    expect(motorStatus(machine, data, work, true).status).toBe("unknown");
    sensor.featureFresh = false;
    expect(state().status).toBe("unknown");
    sensor.featureFresh = true;
    sensor.vibrationEvaluations[0].zone = "?";
    expect(state().status).toBe("unknown");
    data.sensors = [];
    expect(state().status).toBe("unknown");
  });

  it("优先显示最高分区，人工确认不等于风险解除", async () => {
    const { sensor, data, state } = await example();
    Object.assign(sensor.vibrationEvaluations[0], { zone: "D", velocityMmS: 6 });
    expect(state().status).toBe("alarm");
    expect(state().reading?.value).toBe(6);
    Object.assign(sensor.vibrationEvaluations[0], { zone: "B", velocityMmS: 2 });
    Object.assign(data.alarms[0], { eventType: "temperature", sensorId: sensor.id, acknowledged: true });
    expect(state().status).toBe("warning");
    data.alarms[0].condition = "recovered";
    expect(state().status).toBe("normal");
  });

  it("登记停机或维护时暂停显示振动读数", async () => {
    const { state, work } = await example();
    work.kind = "stop";
    expect(state().status).toBe("stopped");
    expect(state().reading).toBeUndefined();
    work.kind = "maintenance";
    expect(state().status).toBe("stopped");
  });
});
