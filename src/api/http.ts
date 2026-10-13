import type { EdgeApi } from "./types";
import type { Snapshot } from "../domain";

const base =
  (import.meta.env.VITE_API_BASE_URL || "").replace(/\/$/, "") + "/api/v1";
async function request<T>(
  path: string,
  body?: unknown,
  method = "POST",
): Promise<T> {
  const response = await fetch(base + path, {
    method: body === undefined ? "GET" : method,
    credentials: "same-origin",
    headers: body === undefined ? {} : { "Content-Type": "application/json" },
    body: body === undefined ? undefined : JSON.stringify(body),
    signal: AbortSignal.timeout(10000),
  });
  const payload = await response.json();
  if (!response.ok)
    throw new Error(payload.message || `服务返回 ${response.status}`);
  return payload as T;
}
const snapshot = () => request<Snapshot>("/snapshot");
export const httpApi: EdgeApi = {
  snapshot,
  saveSensor: (config) =>
    request(`/sensors/${encodeURIComponent(config.id)}/config`, config, "PUT"),
  testConnection: (config) =>
    request(`/sensors/${encodeURIComponent(config.id)}/test`, config),
  setMonitoring: (id, enabled) =>
    request(`/sensors/${encodeURIComponent(id)}/monitoring`, { enabled }),
  startLearning: (sensorId, mode) => request("/learning", { sensorId, mode }),
  cancelLearning: (id) =>
    request(`/learning/${encodeURIComponent(id)}/cancel`, {}),
  selectModel: (id, route, source) =>
    request(`/sensors/${encodeURIComponent(id)}/models`, { route, source }),
  saveMachine: (machine) => request("/machines", machine),
  saveTask: (task) => request("/diagnostics", task),
  acknowledgeAlarm: (id) =>
    request(`/alarms/${encodeURIComponent(id)}/acknowledge`, {}),
  async resetDemo() {
    throw new Error("真实连接模式不支持重置演示数据。");
  },
  subscribe(onData, onError) {
    let stopped = false;
    let timer: ReturnType<typeof setTimeout>;
    const poll = async () => {
      try {
        const value = await snapshot();
        if (!stopped) onData(value);
      } catch (error) {
        if (!stopped) onError(error);
      }
      if (!stopped) timer = setTimeout(poll, 3000);
    };
    timer = setTimeout(poll, 3000);
    return () => {
      stopped = true;
      clearTimeout(timer);
    };
  },
};
