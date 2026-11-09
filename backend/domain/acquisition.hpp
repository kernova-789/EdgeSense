#pragma once

#include "domain/types.hpp"

namespace edgesense {

// 驱动 sensor_acquisition_status 的一次原子状态读回。
struct AcquisitionState {
  std::string connection;
  std::string route;
  bool busy = false;
  bool manual_active = false;
  bool manual_pending = false;
  std::string idle_reason;
  std::string requested_mode;
  std::string applied_mode;
  std::uint64_t config_version = 0;
  std::uint64_t applied_config_version = 0;
  bool config_pending() const { return config_version != applied_config_version; }
};

struct AcquisitionSnapshot {
  AcquisitionState state;
  std::string observed_at; // 状态读回时刻，不是数据采样时刻。
};

} // namespace edgesense
