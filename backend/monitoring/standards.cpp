#include "monitoring/standards.hpp"

#include <algorithm>
#include <cmath>

namespace edgesense {
namespace {

struct Standard {
  std::string_view id;
  std::string_view rule_prefix;
  bool (*applicable)(const VibrationContext &);
};

constexpr Standard standards[] = {
    {"GB/T 6075.3-2011", "gb6075-2011", [](const VibrationContext &c) {
       return c.rated_power_kw > 15 && c.rated_rpm >= 120 && c.rated_rpm <= 15000 &&
           c.running_rpm >= 120 && c.running_rpm <= 15000;
     }},
    {"GB/T 41850.1-2024", "gb41850-2024", [](const VibrationContext &c) {
       return c.rated_power_kw > 0 && c.rated_rpm > 0;
     }},
};

const Standard *find_standard(std::string_view id) {
  const auto it = std::find_if(std::begin(standards), std::end(standards),
      [id](const auto &standard) { return standard.id == id; });
  return it == std::end(standards) ? nullptr : it;
}

} // namespace

std::string vibration_rule_id(const VibrationProfile &profile) {
  const auto *standard = find_standard(profile.standard);
  return standard ? std::string(standard->rule_prefix) + "-" + profile.channel : std::string{};
}

bool valid_vibration_profile(const VibrationProfile &p) {
  const auto &b = p.boundaries_mm_s;
  const bool channel = p.channel == "velocity_x_rms" || p.channel == "velocity_y_rms" ||
      p.channel == "velocity_z_rms" || p.channel == "velocity_x_low_freq_rms" ||
      p.channel == "velocity_y_low_freq_rms" || p.channel == "velocity_z_low_freq_rms";
  return find_standard(p.standard) && !p.basis.empty() && p.basis != p.standard && !p.group.empty() &&
      (p.support == "rigid" || p.support == "flexible") && channel &&
      std::isfinite(p.low_hz) && std::isfinite(p.high_hz) && p.low_hz > 0 && p.high_hz > p.low_hz &&
      std::isfinite(p.min_rpm) && std::isfinite(p.max_rpm) && p.min_rpm > 0 && p.min_rpm <= p.max_rpm &&
      std::isfinite(b[2]) && b[0] > 0 && b[0] < b[1] && b[1] < b[2];
}

VibrationAssessment assess_vibration(const VibrationProfile &profile, const VibrationContext &context) {
  if (!valid_vibration_profile(profile)) return {'?', "分区配置缺少适用分册或测量依据"};
  if (!context.non_rotating || !context.measurement_verified) return {'?', "测点安装和测量频带待确认"};
  if (!context.steady) return {'?', "没有当前稳态工况记录"};
  if (context.running_rpm < profile.min_rpm || context.running_rpm > profile.max_rpm ||
      !find_standard(profile.standard)->applicable(context)) return {'?', "机组功率或转速超出适用范围"};
  if (!context.velocity_mm_s || !std::isfinite(*context.velocity_mm_s) || *context.velocity_mm_s < 0)
    return {'?', "缺少有效的速度 RMS"};
  const auto &b = profile.boundaries_mm_s;
  const auto zone = std::upper_bound(b.begin(), b.end(), *context.velocity_mm_s) - b.begin();
  return {static_cast<char>('A' + zone), ""};
}

} // namespace edgesense
