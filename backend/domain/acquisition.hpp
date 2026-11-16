#pragma once

#include "domain/types.hpp"

namespace edgesense {

// 驱动 sensor_acquisition_status 的一次原子状态读回。
// 以下字符串由 sensor_acquisition_status 解析得到，不是待下发配置；默认空串表示尚未取得有效状态。
struct AcquisitionState {
  std::string connection; // 连接阶段：startup/matching/switching/configuring/verifying/ready/backoff/stopped；例 "ready"。
  std::string route; // 实际路线："none"/"feature"/"raw"/"sound"；例 "raw"，没有 "alternating"（那是配置模式）。
  bool busy = false;
  bool manual_active = false;
  bool manual_pending = false;
  std::string idle_reason; // 驱动原因文本；例 "none"（忙）、"interval"（等周期）、"buffer_disabled"；还可能为 manual_queued/manual_wait/firmware_blocked/offline 或连接阶段。
  std::string requested_mode; // 请求模式，只能为 "feature"/"raw"/"sound"/"alternating"；例 "alternating"，不表示实际正在采哪条路线。
  std::string applied_mode; // 已生效模式；同 requested_mode 的四个值，首次配置应用前可为 "none"；例 "feature"。
  std::uint64_t config_version = 0;
  std::uint64_t applied_config_version = 0;
  bool config_pending() const { return config_version != applied_config_version; }
};

struct AcquisitionSnapshot {
  AcquisitionState state;
  std::string observed_at; // 本次状态读回的 UTC，例 "2026-11-16T03:20:10Z"；由读取函数生成，不是传感器采样时刻。
};

} // namespace edgesense
