#pragma once

#include "sensor/iio_scan.hpp"
#include "sensor/sound_device_io.hpp"
#include <atomic>
#include <functional>

namespace edgesense {

struct SoundSamples {
  std::vector<std::int32_t> values;
  std::int64_t first_timestamp_ns = 0;
  std::int64_t last_timestamp_ns = 0;
};

struct SoundStreamRequest {
  const ScanLayout &layout;
  const std::atomic<bool> &stopping;
  std::chrono::steady_clock::time_point deadline;
  std::function<std::optional<Error>()> trigger;
};

// 只消费已打开的流；触发线程在返回前由 RAII 回收，不配置或关闭 Buffer。
Result<SoundSamples> consume_sound_stream(IioStream &stream, const SoundStreamRequest &request,
                                        SoundCaptureEvidence &evidence);

} // namespace edgesense
