#pragma once

#include "sensor/detail.hpp"
#include "sensor/device_io.hpp"

#include <atomic>

namespace edgesense {

inline constexpr std::size_t waveform_samples_per_packet = 64;

struct WaveformParameters {
  std::size_t sample_count = 0;
  std::size_t buffer_length = 0;
  std::uint32_t rate_millihz = 0;
  std::chrono::milliseconds timeout{};
  std::optional<std::array<double, 3>> acceleration_scales;
};

bool raw_sample_count_valid(std::int64_t count);
Result<WaveformParameters> read_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const std::string &value);
std::optional<Error> verify_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const WaveformParameters &parameters, const WaveformStatus &completed);

class AttributeReader;
std::optional<WaveformStatus> observe_waveform_status(AttributeReader &reader, DeviceRole role);
std::optional<Error> waveform_capture_precondition(const DeviceObservation &device, DeviceRole role,
    bool in_progress = false);

WaveformCaptureOutcome capture_waveform(IioDeviceIo &io, const DeviceMapping &mapping,
    const DeviceOperation &task, const std::atomic<bool> &stopping, const std::string &expected_identity = {},
    const CaptureDeadlineObserver &on_deadline = {}, std::optional<std::chrono::milliseconds> timeout_override = {});

} // namespace edgesense
