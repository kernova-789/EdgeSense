#pragma once
#include "domain/operation.hpp"
#include <functional>
#include <variant>
namespace edgesense {
// 驱动波形状态。active_id 是在途批次，id 是上一次完成的批次。
struct WaveformStatus {
  std::uint64_t active_id = 0;
  std::uint64_t id = 0;
  std::uint32_t source = 0;
  std::uint32_t expected_samples = 0;
  std::uint32_t published_samples = 0;
  std::uint32_t sampling_rate_millihz = 0;
  std::uint32_t packets = 0;
  std::uint32_t sequence_gaps = 0;
  std::uint32_t crc_errors = 0;
  std::uint32_t frame_errors = 0;
  std::uint32_t ignored_bytes = 0;
  std::uint32_t elapsed_ms = 0;
  std::int32_t error = 0;
};

inline constexpr std::array waveform_roles{DeviceRole::raw, DeviceRole::sound};

struct VibrationSamples {
  std::vector<std::array<std::int16_t, 3>> counts; // 依次保存 X、Y、Z，三轴属于同一个 IIO 记录。
  std::array<double, 3> scales{}; // 每计数对应的 m/s²。
};
using SoundSamples = std::vector<std::int32_t>;
using WaveformSamples = std::variant<VibrationSamples, SoundSamples>;

// 通过批次和清理校验后发布。IIO 时间戳属于 source_clock，完成时间属于主机 UTC。
struct WaveformBatch {
  std::string id;
  std::string operation_id;
  std::string revision;
  std::string device_generation;
  std::string completed_at;
  std::string source_clock;
  double sample_rate_hz = 0;
  std::int64_t first_iio_timestamp_ns = 0;
  std::int64_t last_iio_timestamp_ns = 0;
  WaveformStatus quality;
  WaveformSamples samples;
};

struct WaveformCaptureOutcome {
  std::shared_ptr<const WaveformBatch> batch;
  OperationReport report;
};

struct CaptureAvailability {
  bool supported = false;
  std::optional<Error> unavailable = Error{"initializing", "等待设备就绪"};
};

struct WaveformObservation {
  std::optional<WaveformStatus> status;
  std::shared_ptr<const WaveformBatch> batch;
  std::chrono::steady_clock::time_point batch_observed_at{};
  bool busy = false;
  bool waiting_cleanup = false;
  bool cleanup_required = false;
  CaptureAvailability capture;
};

// 先发布准备阶段期限，准备好后更新为本批收流期限。
using CaptureDeadlineObserver = std::function<void(std::chrono::steady_clock::time_point)>;

} // namespace edgesense
