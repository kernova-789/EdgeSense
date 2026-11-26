import { validateSnapshot, validateConnectionTest } from "./validation";
import type { EdgeApi } from "./types";
import type { IioOperation, SensorTelemetry } from "../telemetry/types";

import { adaptSnapshot, adaptTelemetry } from "./deviceWire";
import {
  validateSupportTicket,
  validateDeviceIdentity,
  type DeviceIdentity,
  type SupportTicket,
} from "../support/types";

export class HttpError extends Error {
  constructor(
    message: string,
    public readonly status: number,
  ) {
    super(message);
  }
}

let operatorToken = "";
export const setOperatorToken = (token: string) => { operatorToken = token; };
export const hasOperatorToken = () => operatorToken.length > 0;

const base =
  (import.meta.env.VITE_API_BASE_URL || "").replace(/\/$/, "") + "/api/v1";
export async function request<T>(
  path: string,
  body?: unknown,
  method = "POST",
  signal?: AbortSignal,
): Promise<T> {
  const controller = new AbortController();
  const abort = () => controller.abort(signal?.reason);
  if (signal?.aborted) abort();
  else signal?.addEventListener("abort", abort, { once: true });
  const timeout = setTimeout(
    () => controller.abort(new DOMException("请求超时", "TimeoutError")),
    10000,
  );
  try {
    const response = await fetch(base + path, {
      method: body === undefined ? "GET" : method,
      credentials: "same-origin",
      headers: body === undefined ? {} : {
        "Content-Type": "application/json",
        ...(operatorToken ? { Authorization: `Bearer ${operatorToken}` } : {}),
      },
      body: body === undefined ? undefined : JSON.stringify(body),
      signal: controller.signal,
    });
    const payload = await response.json().catch(() => {
      if (!response.ok)
        throw new HttpError(`服务返回 ${response.status}`, response.status);
      throw new Error("服务返回了无法识别的数据。");
    });
    if (!response.ok)
      throw new HttpError(
        payload?.message || `服务返回 ${response.status}`,
        response.status,
      );
    return payload as T;
  } catch (error) {
    if (controller.signal.reason?.name === "TimeoutError")
      throw new DOMException(
        "请求超时。设备任务可能仍在执行，请刷新状态后再决定是否重试。",
        "TimeoutError",
      );
    throw error;
  } finally {
    clearTimeout(timeout);
    signal?.removeEventListener("abort", abort);
  }
}
const snapshot = async (signal?: AbortSignal) =>
  validateSnapshot(
    adaptSnapshot(await request<unknown>("/snapshot", undefined, "GET", signal)),
  );
const adaptOperation = (operation: IioOperation): IioOperation => operation.result
  ? { ...operation, result: adaptTelemetry(operation.result) as SensorTelemetry }
  : operation;
const mutate = async (path: string, body: unknown, method = "POST") =>
  validateSnapshot(adaptSnapshot(await request<unknown>(path, body, method)));
const mutateSensor = async (
  id: string,
  path: string,
  body: unknown,
  method = "POST",
) => {
  const value = await mutate(path, body, method);
  if (!value.sensors.some((sensor) => sensor.id === id))
    throw new Error("配置响应缺少本次传感器，结果尚未确认，请刷新状态。");
  return value;
};
export const httpApi: EdgeApi = {
  snapshot,
  async deviceIdentity(signal) {
    return validateDeviceIdentity(
      await request<DeviceIdentity>(
        "/device/identity",
        undefined,
        "GET",
        signal,
      ),
      "device",
    );
  },
  async currentSupport(deviceId, signal) {
    const value = await request<SupportTicket | null>(
      "/support/requests/current",
      undefined,
      "GET",
      signal,
    );
    return value === null
      ? null
      : validateSupportTicket(value, "device", deviceId);
  },
  async decideRemote(id, deviceId, sessionId, decision) {
    const value = validateSupportTicket(
      await request<SupportTicket>(
        `/support/requests/${encodeURIComponent(id)}/remote-sessions/${encodeURIComponent(sessionId)}/decision`,
        { deviceId, decision },
      ),
      "device",
      deviceId,
    );
    if (value.id !== id || value.remote?.id !== sessionId)
      throw new Error("返回的远程会话与本次申请不匹配。");
    return value;
  },
  async stopSupport(id, deviceId) {
    const value = validateSupportTicket(
      await request<SupportTicket>(
        `/support/requests/${encodeURIComponent(id)}/stop`,
        { deviceId },
      ),
      "device",
      deviceId,
    );
    if (value.id !== id || !["closed", "resolved"].includes(value.state))
      throw new Error("设备尚未确认结束本次协助。");
    return value;
  },
  async submitSupport(input) {
    const ticket = validateSupportTicket(
      await request<SupportTicket>("/support/requests", input),
      "device",
      input.deviceId,
    );
    if (
      ticket.clientRequestId !== input.clientRequestId ||
      ticket.assistance !== input.assistance
    )
      throw new Error("协助服务返回的请求编号不匹配。");
    return ticket;
  },
  async supportTicket(id, deviceId, signal) {
    const ticket = validateSupportTicket(
      await request<SupportTicket>(
        `/support/requests/${encodeURIComponent(id)}`,
        undefined,
        "GET",
        signal,
      ),
      "device",
      deviceId,
    );
    if (ticket.id !== id) throw new Error("协助服务返回的工单编号不匹配。");
    return ticket;
  },
  telemetry: async (id, signal) =>
    adaptTelemetry(await request<unknown>(
      `/sensors/${encodeURIComponent(id)}/telemetry`,
      undefined,
      "GET",
      signal,
    )) as SensorTelemetry,
  writeIio: async (id, write, signal) =>
    adaptOperation(await request<IioOperation>(
      `/sensors/${encodeURIComponent(id)}/iio/operations`,
      write,
      "POST",
      signal,
    )),
  iioOperation: async (id, operationId, signal) =>
    adaptOperation(await request<IioOperation>(
      `/sensors/${encodeURIComponent(id)}/iio/operations/${encodeURIComponent(operationId)}`,
      undefined,
      "GET",
      signal,
    )),
  saveSensor: (config) =>
    mutateSensor(
      config.id,
      `/sensors/${encodeURIComponent(config.id)}/config`,
      config,
      "PUT",
    ),
  testConnection: async (config) =>
    validateConnectionTest(
      await request(`/sensors/${encodeURIComponent(config.id)}/test`, config),
    ),
  setMonitoring: (id, enabled) =>
    mutateSensor(id, `/sensors/${encodeURIComponent(id)}/monitoring`, {
      enabled,
    }),
  startLearning: (sensorId, mode) => mutate("/learning", { sensorId, mode }),
  cancelLearning: (id) =>
    mutate(`/learning/${encodeURIComponent(id)}/cancel`, {}),
  selectModel: (id, route, source) =>
    mutateSensor(id, `/sensors/${encodeURIComponent(id)}/models`, {
      route,
      source,
    }),
  saveMachine: (machine) => mutate("/machines", machine),
  saveTask: (task) => mutate("/diagnostics", task),
  acknowledgeAlarm: (id) =>
    mutate(`/alarms/${encodeURIComponent(id)}/acknowledge`, {}),
  async resetDemo() {
    throw new Error("真实连接模式不支持重置演示数据。");
  },
  subscribe(onData, onError) {
    let stopped = false;
    let timer: ReturnType<typeof setTimeout> | undefined;
    let pending: AbortController | undefined;
    const poll = async () => {
      if (stopped || document.hidden || pending) return;
      const controller = new AbortController();
      pending = controller;
      try {
        const value = await snapshot(controller.signal);
        if (!stopped && !controller.signal.aborted) onData(value);
      } catch (error) {
        if (!stopped && !controller.signal.aborted) onError(error);
      }
      if (pending === controller) {
        pending = undefined;
        if (!stopped && !document.hidden) timer = setTimeout(poll, 3000);
      }
    };
    const visibility = () => {
      clearTimeout(timer);
      if (document.hidden) {
        pending?.abort();
        pending = undefined;
      } else void poll();
    };
    document.addEventListener("visibilitychange", visibility);
    if (!document.hidden) timer = setTimeout(poll, 3000);
    return () => {
      stopped = true;
      clearTimeout(timer);
      pending?.abort();
      document.removeEventListener("visibilitychange", visibility);
    };
  },
};

export const updateMonitoring = (route: "bindings" | "work", value: unknown) => mutate(`/monitoring/${route}`, value);
export const confirmMonitoringAlarm = (id: string, note: string) => mutate(`/alarms/${encodeURIComponent(id)}/acknowledge`, { note });
