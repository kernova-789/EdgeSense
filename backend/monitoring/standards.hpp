#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace edgesense {

struct VibrationProfile {
  std::string standard, basis, group, support, channel;
  double low_hz = 0, high_hz = 0;
  double min_rpm = 0, max_rpm = 0;
  std::array<double, 3> boundaries_mm_s{};
};

struct VibrationContext {
  double rated_power_kw = 0, rated_rpm = 0, running_rpm = 0;
  bool steady = false, non_rotating = false, measurement_verified = false;
  std::optional<double> velocity_mm_s;
};

struct VibrationAssessment {
  char zone = '?';
  std::string_view reason;
};

bool valid_vibration_profile(const VibrationProfile &profile);
std::string vibration_rule_id(const VibrationProfile &profile);
VibrationAssessment assess_vibration(const VibrationProfile &profile, const VibrationContext &context);

} // namespace edgesense
