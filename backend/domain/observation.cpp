#include "domain/observation.hpp"

#include <algorithm>

namespace edgesense {

bool DeviceObservation::has_fresh_features(int stale_after_ms) const {
  if (!online || !feature.report.succeeded() || !feature.sample_age_ms || !acquisition ||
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

bool DeviceObservation::is_acquiring_sound() const {
  return mapping && online && sound.busy && !sound.waiting_cleanup && !sound.cleanup_required;
}

bool DeviceObservation::has_fresh_sound_batch(int stale_after_ms) const {
  if (!mapping || !online || sound.cleanup_required || !sound.batch ||
      sound.batch->device_generation != device_generation) return false;
  const auto age = std::chrono::steady_clock::now() - sound.batch_observed_at;
  return age >= std::chrono::steady_clock::duration::zero() && age < std::chrono::milliseconds{stale_after_ms};
}

} // namespace edgesense
