#pragma once

#include "domain/observation.hpp"
#include "sensor/iio/device_io.hpp"
#include "sensor/iio/iio.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace edgesense {

inline constexpr std::size_t waveform_samples_per_packet = 64;

struct WaveformParameters {
  std::size_t sample_count = 0;
  std::size_t buffer_length = 0;
  std::uint32_t rate_millihz = 0;
  std::chrono::milliseconds timeout{};
  std::optional<std::array<double, 3>> acceleration_scales;
};

Result<std::array<double, 3>> read_raw_acceleration_scales(IioDeviceIo &io, const DeviceMapping &mapping);
Result<std::size_t> read_waveform_stream_buffer_length(IioDeviceIo &io, const DeviceMapping &mapping, DeviceRole role);
bool valid_waveform_sampling_rate_millihz(DeviceRole role, std::uint32_t rate_millihz);

Result<WaveformParameters> read_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const std::string &value);
std::optional<Error> verify_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const WaveformParameters &parameters, const WaveformStatus &completed);

Result<WaveformStatus> parse_waveform_status(const std::string &text, DeviceRole role);
Result<WaveformHistory> parse_waveform_history(const std::string &text, DeviceRole role);

class AttributeReader;
std::optional<WaveformStatus> observe_waveform_status(AttributeReader &reader, DeviceRole role);
void observe_waveform_telemetry(AttributeReader &reader, DeviceRole role, WaveformObservation &target);

bool schedule_selects_waveform_automatic(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled);

std::optional<Error> waveform_capture_precondition(const DeviceObservation &device, DeviceRole role,
    bool in_progress = false, bool stream_owned = false);

WaveformCaptureOutcome capture_waveform(IioDeviceIo &io, const DeviceMapping &mapping,
    const DeviceOperation &task, const std::atomic<bool> &stopping, const std::string &expected_identity = {},
    const CaptureDeadlineObserver &on_deadline = {}, std::optional<std::chrono::milliseconds> timeout_override = {});

struct ManualWaveformTicket {
  std::string operation_id;
  std::string requested_value;
  std::string revision;
  std::string device_generation;
  CaptureDeadlineObserver on_deadline;
  std::optional<std::chrono::milliseconds> timeout_override;
};

// 管理单条波形路线的连续自动收流，并支持在同一已启用流上无损穿插手动单批采集。
class WaveformStreamBridge {
public:
  WaveformStreamBridge() = default;
  WaveformStreamBridge(const WaveformStreamBridge &) = delete;
  WaveformStreamBridge &operator=(const WaveformStreamBridge &) = delete;

  OperationReport run(IioDeviceIo &io, const DeviceMapping &mapping, DeviceRole role,
      const std::string &revision, const std::string &device_generation, const std::string &batch_prefix,
      const std::string &expected_identity, const std::atomic<bool> &stopping,
      const std::function<bool()> &keep_running,
      const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_automatic_batch,
      const std::function<void(bool, const std::optional<Error> &)> &on_state_change = {});

  bool is_streaming() const;
  std::optional<Error> wait_until_streaming(std::chrono::steady_clock::time_point deadline,
      const std::atomic<bool> &stopping);

  WaveformCaptureOutcome capture_manual(const ManualWaveformTicket &ticket, const std::atomic<bool> &stopping);

private:
  struct ManualWaiter {
    std::uint64_t previous_id = 0;
    std::size_t expected_samples = 0;
    std::shared_ptr<WaveformBatch> batch;
    std::optional<Error> error;
    bool finished = false;
  };

  mutable std::mutex mutex_;
  std::condition_variable cv_;
  IioDeviceIo *io_ = nullptr;
  DeviceMapping mapping_;
  DeviceRole role_ = DeviceRole::raw;
  std::string initial_clock_;
  bool starting_ = false;
  bool streaming_ = false;
  std::optional<Error> last_error_;
  ManualWaiter *active_manual_ = nullptr;
  bool manual_inflight_ = false;
};

} // namespace edgesense
