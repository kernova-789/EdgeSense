#pragma once

#include "sensor/sound_device_io.hpp"
#include <atomic>

namespace edgesense {

struct SoundCaptureOutcome {
  std::shared_ptr<const SoundBatch> batch; // 数据与 Buffer 清理均成功时才发布。
  std::optional<Error> error;
  bool cleanup_required = false;        // Buffer 停止未确认，需要处理后才能再次采集。
  SoundCaptureEvidence evidence;
};

// 配置固定声音布局 → 并行触发/消费 → 校验 → RAII 停流与释放所有权。
// 不保存或回滚旧配置；停止、超时及 EINTR 均不重发触发。
SoundCaptureOutcome capture_sound(const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id,
    const std::atomic<bool> &stopping, SoundDeviceIo *device_io = nullptr,
    std::chrono::milliseconds timeout = std::chrono::seconds{45});

} // namespace edgesense
