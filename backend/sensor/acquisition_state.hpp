#pragma once

#include "domain/types.hpp"

namespace edgesense {

// 新驱动的调度快照；仅用于现有手动声音任务的准入和上下文校验。
struct AcquisitionState {
  std::string connection;
  std::string requested_mode;
  std::string applied_mode;
  std::uint64_t config_version = 0;
  std::uint64_t applied_config_version = 0;
  bool config_pending = false;
};

Result<AcquisitionState> parse_acquisition_state(const std::string &text);
// 自动声音会与手动任务共享同一流，当前单批 API 无法区分两者。
std::optional<Error> manual_sound_schedule_error(const AcquisitionState &state,
    const std::optional<std::string> &alternating_sound_enabled);
// API 能力与任务准入复用同一份只读检查；执行时仍须重新读取硬件。
std::optional<Error> sound_capture_precondition(const Observation &observation);

} // namespace edgesense
