#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace edgesense {

struct VibrationProfile {
  std::string standard; // 振动评定标准号，仅支持 "GB/T 6075.3-2011" 或 "GB/T 41850.1-2024"。
  std::string basis;    // 具体分册/条款测量依据（非空且不与 standard 相同），例 "表A.1 刚性支承第2组"。
  std::string group;    // 机器分组标识，例 "group-2" 或 "第2组"。
  std::string support;  // 支承方式，仅支持 "rigid"（刚性）或 "flexible"（挠性）。
  std::string channel;  // 速度有效值特征通道名，仅支持 "velocity_{x,y,z}_rms" 或 "velocity_{x,y,z}_low_freq_rms"。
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
  std::string_view reason; // 无法评定（zone=='?'）时的中文原因说明，例 "没有当前稳态工况记录"；成功评定 A～D 时为空串。
};

bool valid_vibration_profile(const VibrationProfile &profile);
// 返回规则 ID，例 "gb6075-2011-velocity_x_rms"；未知标准返回空串。
std::string vibration_rule_id(const VibrationProfile &profile);
VibrationAssessment assess_vibration(const VibrationProfile &profile, const VibrationContext &context);

} // namespace edgesense
