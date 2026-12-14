#include "domain/observation.hpp"

#include <algorithm>
#include <stdexcept>

namespace edgesense {

std::optional<Error> DeviceObservation::acquisition_error() const {
  if (acquisition) return std::nullopt;
  const auto it = properties.find("feature/sensor_acquisition_status");
  if (it != properties.end() && it->second.error && it->second.error->code == "invalid_acquisition_status")
    return it->second.error;
  return Error{"acquisition_status_unavailable", "驱动调度状态不可用"};
}

bool DeviceObservation::has_fresh_features(int stale_after_ms) const {
  if (!online || !feature.report.succeeded() || !feature.sample_age_ms || !acquisition || !acquisition->state.feature_valid ||
      !feature.report.after_state) return false;
  const auto &observed_state = feature.report.after_state->state;
  if (observed_state.config_version != acquisition->state.config_version ||
      observed_state.applied_config_version != acquisition->state.applied_config_version) return false;
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - feature.age_observed_at).count();
  return elapsed >= 0 && static_cast<std::uint64_t>(elapsed) + *feature.sample_age_ms <
      static_cast<std::uint64_t>(stale_after_ms);
}

bool DeviceObservation::has_ready_features(int stale_after_ms) const {
  return has_fresh_features(stale_after_ms) &&
      std::any_of(feature.measurements.begin(), feature.measurements.end(),
          [](const auto &entry) { return entry.second.quantity.has_value(); });
}

WaveformObservation &DeviceObservation::waveform(DeviceRole role) {
  return const_cast<WaveformObservation &>(std::as_const(*this).waveform(role));
}

const WaveformObservation &DeviceObservation::waveform(DeviceRole role) const {
  switch (role) {
  case DeviceRole::raw: return raw;
  case DeviceRole::sound: return sound;
  case DeviceRole::feature: break;
  }
  throw std::invalid_argument("端点没有波形观察状态");
}

bool DeviceObservation::has_fresh_waveform(DeviceRole role, int stale_after_ms) const {
  const auto &observed = waveform(role);
  if (!mapping || !online || observed.cleanup_required || !observed.batch ||
      observed.batch->device_generation != device_generation) return false;
  const auto age = std::chrono::steady_clock::now() - observed.batch_observed_at;
  return age >= std::chrono::steady_clock::duration::zero() && age < std::chrono::milliseconds{stale_after_ms};
}

} // namespace edgesense
