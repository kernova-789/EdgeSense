#pragma once

#include "sensor/iio/device_io.hpp"
#include "domain/sound.hpp"
#include "domain/operation.hpp"
#include <atomic>

namespace edgesense {

struct SoundCaptureOutcome {
  std::shared_ptr<const SoundBatch> batch;
  OperationReport report;
};

// 配置固定声音布局 → 并行触发/消费 → 校验 → RAII 停流与释放所有权。
// 不保存或回滚旧配置；停止、超时及 EINTR 均不重发触发。
// 字符串均绑定当前任务：revision 如 "cfg-9ab7d2"，generation 如 "device-314159265-0-1"，operation_id 如 "sound-1a2b3c4d-1"。
// 它们由 Collector/队列传入；不能自行用采样率、驱动计数或 client_request_id 代替。
SoundCaptureOutcome capture_sound(const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id,
    const std::atomic<bool> &stopping, IioDeviceIo *device_io = nullptr,
    std::chrono::milliseconds timeout = std::chrono::seconds{45});

} // namespace edgesense
