import type { EdgeApi } from "./api/types";
import type { SensorTelemetry } from "./telemetry/types";

export interface ServiceCapabilities {
  readOnly: boolean;
  configuration: boolean;
  learning: boolean;
  history: boolean;
  remoteSupport: boolean;
  iioWrite?: boolean;
  soundCapture?: boolean;
  rawCapture?: boolean;
  firmwareUpdate?: boolean;
  monitoring?: boolean;
  assetManagement?: boolean;
  alarmAcknowledgement?: boolean;
}

export interface CapabilityState {
  supported: boolean;
  available: boolean;
  reason: string;
}

export interface DeviceCapabilities {
  configuration: CapabilityState;
  rawCapture: CapabilityState;
  soundCapture: CapabilityState;
  firmwareUpdate: CapabilityState;
  featureHistory: CapabilityState;
}

export type ServiceAction = Exclude<keyof ServiceCapabilities, "readOnly" | "history"> | "demoReset";

const labels: Record<ServiceAction, string> = {
  configuration: "设置写入",
  learning: "学习与模型操作",
  remoteSupport: "远程协助",
  iioWrite: "IIO 写入",
  soundCapture: "声音采集",
  rawCapture: "振动批次采集",
  firmwareUpdate: "固件升级",
  monitoring: "监测控制",
  assetManagement: "机器与任务设置",
  alarmAcknowledgement: "告警确认",
  demoReset: "演示重置",
};

/** Missing capabilities fail closed for a real service; demo remains independent. */
export function serviceActionReason(
  capabilities: ServiceCapabilities | undefined,
  action: ServiceAction,
  mock = false,
): string {
  if (mock) return "";
  if (action === "demoReset") return "真实设备不提供演示重置。";
  if (!capabilities) return "尚未取得服务能力，暂不能执行此操作。";
  if (capabilities.readOnly) return `设备服务当前仅开放读取，${labels[action]}尚未开放。`;
  return capabilities[action] === true ? "" : `设备服务尚未开放${labels[action]}。`;
}

export function capabilityReasonText(reason: string): string {
  const known: Record<string, string> = {
    model_not_supported: "此型号不支持此功能。",
    unsupported_model: "此型号不支持此功能。",
    device_missing: "对应设备尚未发现。",
    device_busy: "此设备正在执行采集任务，请等待收尾。",
    recovery_required: "设备配置恢复未确认，需先处理恢复问题。",
    operation_pending_cleanup: "声音操作仍在收尾，暂不接受新的采集。",
    sound_capture_disabled: "服务尚未启用声音采集。",
    device_unavailable: "当前设备尚不可用。",
    missing_device: "对应设备尚未发现。",
    offline: "设备离线，暂不可用。",
    invalid_status: "设备状态格式无效，请检查驱动读回。",
    invalid_sound_status: "声音状态格式无效，请检查驱动读回。",
    service_not_implemented: "设备服务尚未开放此功能。",
    not_implemented: "设备服务尚未开放此功能。",
    service_read_only: "设备服务当前仅开放读取。",
    attribute_missing: "驱动未提供此属性。",
    role_missing: "对应的 IIO 设备尚未发现。",
    ENOENT: "驱动未提供此属性。",
    ENODATA: "驱动尚无可读数据。",
    EACCES: "当前服务没有读取此属性的权限。",
  };
  return known[reason] || (/^[a-z_]+$/.test(reason) ? "当前设备暂不可用。" : reason) || "当前设备暂不可用。";
}

export function iioWriteReason(telemetry: SensorTelemetry, key: string): string {
  const mock = telemetry.source === "mock";
  const action: ServiceAction = key === "feature/sensor_sound_capture"
    ? "soundCapture"
    : key === "feature/sensor_raw_capture" ? "rawCapture"
      : key === "feature/sensor_firmware_update" ? "firmwareUpdate" : "iioWrite";
  const instance = action === "soundCapture" ? telemetry.deviceCapabilities?.soundCapture
    : action === "rawCapture" ? telemetry.deviceCapabilities?.rawCapture
      : action === "firmwareUpdate" ? telemetry.deviceCapabilities?.firmwareUpdate
        : telemetry.deviceCapabilities?.configuration;
  if (!mock && instance && !instance.supported) return capabilityReasonText(instance.reason || "model_not_supported");
  const serviceReason = serviceActionReason(telemetry.serviceCapabilities, action, mock);
  if (serviceReason) return serviceReason;
  if (!mock && instance && !instance.available) return capabilityReasonText(instance.reason);
  const attribute = telemetry.attributeCapabilities?.[key];
  if (!mock && attribute && (!attribute.supported || attribute.present === false))
    return capabilityReasonText(attribute.reason);
  return "";
}

/** Guard the UI transport as well as buttons, including programmatic/stale clicks. */
export function guardDeviceApi(
  transport: EdgeApi,
  capabilities: () => ServiceCapabilities | undefined,
): EdgeApi {
  const run = async <T>(action: ServiceAction, task: () => Promise<T>): Promise<T> => {
    const reason = serviceActionReason(capabilities(), action);
    if (reason) throw new Error(reason);
    return task();
  };
  return {
    ...transport,
    saveSensor: (...args) => run("configuration", () => transport.saveSensor(...args)),
    testConnection: (...args) => run("configuration", () => transport.testConnection(...args)),
    writeIio: (...args) => run(args[1].key === "feature/sensor_sound_capture" ? "soundCapture"
      : args[1].key === "feature/sensor_raw_capture" ? "rawCapture"
        : args[1].key === "feature/sensor_firmware_update" ? "firmwareUpdate" : "iioWrite", () => transport.writeIio(...args)),
    setMonitoring: (...args) => run("monitoring", () => transport.setMonitoring(...args)),
    startLearning: (...args) => run("learning", () => transport.startLearning(...args)),
    cancelLearning: (...args) => run("learning", () => transport.cancelLearning(...args)),
    selectModel: (...args) => run("learning", () => transport.selectModel(...args)),
    saveMachine: (...args) => run("assetManagement", () => transport.saveMachine(...args)),
    saveTask: (...args) => run("assetManagement", () => transport.saveTask(...args)),
    acknowledgeAlarm: (...args) => run("alarmAcknowledgement", () => transport.acknowledgeAlarm(...args)),
    resetDemo: (...args) => run("demoReset", () => transport.resetDemo(...args)),
    deviceIdentity: (...args) => run("remoteSupport", () => transport.deviceIdentity(...args)),
    currentSupport: (...args) => run("remoteSupport", () => transport.currentSupport(...args)),
    submitSupport: (...args) => run("remoteSupport", () => transport.submitSupport(...args)),
    supportTicket: (...args) => run("remoteSupport", () => transport.supportTicket(...args)),
    decideRemote: (...args) => run("remoteSupport", () => transport.decideRemote(...args)),
    stopSupport: (...args) => run("remoteSupport", () => transport.stopSupport(...args)),
  };
}

export function validServiceCapabilities(value: unknown): value is ServiceCapabilities {
  if (!value || typeof value !== "object" || Array.isArray(value)) return false;
  const fields = value as Record<string, unknown>;
  return ["readOnly", "configuration", "learning", "history", "remoteSupport"].every(key => typeof fields[key] === "boolean") &&
    ["iioWrite", "soundCapture", "rawCapture", "firmwareUpdate", "monitoring", "assetManagement", "alarmAcknowledgement"]
      .every(key => fields[key] === undefined || typeof fields[key] === "boolean");
}

export function validDeviceCapabilities(value: unknown): value is DeviceCapabilities {
  if (!value || typeof value !== "object" || Array.isArray(value)) return false;
  const fields = value as Record<string, unknown>;
  return ["configuration", "rawCapture", "soundCapture", "firmwareUpdate", "featureHistory"].every(key => {
    const field = fields[key];
    if (!field || typeof field !== "object" || Array.isArray(field)) return false;
    const state = field as Record<string, unknown>;
    return typeof state.supported === "boolean" && typeof state.available === "boolean" && typeof state.reason === "string" &&
      (state.supported || !state.available);
  });
}
