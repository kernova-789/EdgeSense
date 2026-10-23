import {
  validateSupportTicket,
  type DeviceIdentity,
  type SupportSubmission,
  type SupportTicket,
} from "./types";
import { createRecordId } from "../utils/recordId";

/** Example only: this is not an identity provisioned for a physical RK3588. */
export const mockDeviceIdentity: DeviceIdentity = Object.freeze({
  id: "DEMO-EDGESENSE-0001",
  serialNumber: "DEMO-RK3588-0001",
  name: "演示边缘终端",
  source: "mock",
  remoteSupportConfigured: true,
});
const key = "edgesense-mock-support-v2";
const bodies = new Map<string, string>();
const clone = <T>(value: T): T => JSON.parse(JSON.stringify(value));
function read(): SupportTicket[] {
  try {
    const value: unknown = JSON.parse(localStorage.getItem(key) || "[]");
    if (!Array.isArray(value)) return [];
    return value.slice(0, 20).flatMap((item) => {
      try {
        return [validateSupportTicket(item, "mock", mockDeviceIdentity.id)];
      } catch {
        return [];
      }
    });
  } catch {
    return [];
  }
}
function save(tickets: SupportTicket[]) {
  try {
    localStorage.setItem(key, JSON.stringify(tickets.slice(0, 20)));
  } catch {
    /* session-only fallback */
  }
  fallback = clone(tickets.slice(0, 20));
}
let fallback: SupportTicket[] = read();
function records() {
  const stored = read();
  return stored.length ? stored : fallback;
}
function checkDevice(id: string) {
  if (id !== mockDeviceIdentity.id) throw new Error("申请不属于这台演示终端。");
}
function get(id: string, deviceId: string) {
  checkDevice(deviceId);
  const tickets = records();
  const ticket = tickets.find((t) => t.id === id && t.deviceId === deviceId);
  if (!ticket) throw new Error("未找到这台终端的协助申请。");
  if (
    ticket.remote &&
    ["awaiting_confirmation", "connecting", "connected"].includes(
      ticket.remote.state,
    ) &&
    Date.parse(ticket.remote.expiresAt) <= Date.now()
  ) {
    ticket.remote.state = "expired";
    ticket.updatedAt = new Date().toISOString();
    save(tickets);
  }
  return { ticket, tickets };
}
export async function submitMockSupport(
  input: SupportSubmission,
): Promise<SupportTicket> {
  checkDevice(input.deviceId);
  const tickets = records(),
    body = JSON.stringify(input);
  const existing = tickets.find(
    (t) => t.clientRequestId === input.clientRequestId,
  );
  if (existing) {
    if (
      bodies.has(input.clientRequestId) &&
      bodies.get(input.clientRequestId) !== body
    )
      throw new Error("同一请求编号的内容不能改变。");
    return clone(existing);
  }
  if (tickets.some((t) => !["closed", "resolved"].includes(t.state)))
    throw new Error("这台终端已有协助申请，请先查看或结束原申请。");
  const now = new Date().toISOString();
  const ticket: SupportTicket = {
    id: `DEMO-${createRecordId()}`,
    clientRequestId: input.clientRequestId,
    deviceId: input.deviceId,
    assistance: input.assistance,
    source: "mock",
    state: "received",
    notification: "queued",
    remote: null,
    createdAt: now,
    updatedAt: now,
    reply: "模拟请求已登记并绑定演示终端，未向硬件部门发送通知。",
  };
  bodies.set(input.clientRequestId, body);
  save([ticket, ...tickets]);
  for (const id of bodies.keys())
    if (
      ![ticket, ...tickets].slice(0, 20).some((t) => t.clientRequestId === id)
    )
      bodies.delete(id);
  return clone(ticket);
}
export async function readMockSupport(
  id: string,
  deviceId: string,
  signal?: AbortSignal,
): Promise<SupportTicket> {
  if (signal?.aborted) throw signal.reason;
  return clone(get(id, deviceId).ticket);
}
export async function currentMockSupport(
  deviceId: string,
  signal?: AbortSignal,
): Promise<SupportTicket | null> {
  checkDevice(deviceId);
  if (signal?.aborted) throw signal.reason;
  const latest = records()[0];
  return latest ? readMockSupport(latest.id, deviceId, signal) : null;
}
/** Explicit demo action, never exposed through the production EdgeApi. */
export async function offerMockRemote(
  id: string,
  deviceId: string,
): Promise<SupportTicket> {
  const { ticket, tickets } = get(id, deviceId);
  if (
    ticket.assistance !== "remote_console" ||
    ["closed", "resolved"].includes(ticket.state)
  )
    throw new Error("该申请不能发起远程会话。");
  if (
    ticket.remote &&
    ["awaiting_confirmation", "connecting", "connected"].includes(
      ticket.remote.state,
    )
  )
    throw new Error("已有待确认或活动中的会话。");
  ticket.state = "in_progress";
  ticket.remote = {
    id: createRecordId(),
    deviceId,
    requestId: id,
    state: "awaiting_confirmation",
    technician: { id: "demo-technician", name: "演示技术支持" },
    scope: "web_console",
    permissions: ["read_status", "configure_sensors", "manage_training"],
    expiresAt: new Date(Date.now() + 15 * 60_000).toISOString(),
  };
  ticket.updatedAt = new Date().toISOString();
  ticket.reply = "模拟技术人员请求操作本终端的网页功能，请确认本次协助。";
  save(tickets);
  return clone(ticket);
}
export async function decideMockRemote(
  id: string,
  deviceId: string,
  sessionId: string,
  decision: "allow" | "decline",
): Promise<SupportTicket> {
  const { ticket, tickets } = get(id, deviceId);
  const session = ticket.remote;
  if (!session || session.id !== sessionId) throw new Error("远程会话不匹配。");
  if (session.state === "connected" && decision === "allow")
    return clone(ticket);
  if (session.state === "ended" && decision === "decline") return clone(ticket);
  if (session.state !== "awaiting_confirmation")
    throw new Error("连接请求已结束或过期，请更新状态。");
  session.state = decision === "allow" ? "connected" : "ended";
  ticket.updatedAt = new Date().toISOString();
  ticket.reply =
    decision === "allow"
      ? "仅演示连接状态，没有建立真实远程连接或执行设备操作。"
      : "已拒绝这一次模拟连接。";
  save(tickets);
  return clone(ticket);
}
export async function stopMockSupport(
  id: string,
  deviceId: string,
): Promise<SupportTicket> {
  const { ticket, tickets } = get(id, deviceId);
  if (
    ticket.remote &&
    ["awaiting_confirmation", "connecting", "connected"].includes(
      ticket.remote.state,
    )
  )
    ticket.remote.state = "ended";
  ticket.state = "closed";
  ticket.updatedAt = new Date().toISOString();
  ticket.reply = "本次模拟协助申请已结束。";
  save(tickets);
  return clone(ticket);
}
