#include "sensor/models/channels.hpp"

namespace edgesense {

std::vector<Channel> xyzs_channels() {
  std::vector<Channel> channel_list{{"temp", Unit::milli_celsius, Unit::celsius}};
  for (const char axis : std::string("xyz")) {
    append_common_axis_channels(channel_list, axis);
    const std::string axis_name(1, axis);
    channel_list.push_back({"accel_" + axis_name + "_high_freq_rms",
                            Unit::acceleration, Unit::acceleration});
    channel_list.push_back({"velocity_" + axis_name + "_low_freq_rms",
                            Unit::velocity, Unit::millimetres_per_second});
  }
  // 保留现有自定义通道及暂缓换算策略；不在此次重构中确认或修改单位。
  for (const auto *channel_key : {"count0_sound_rms_db", "count1_sound_peak_db",
                                 "count2_sound_peak_to_peak_db", "count3_zero_crossing_rate_percent",
                                 "count4_spectral_centroid_hz", "count5_spectral_flux"})
    channel_list.push_back({channel_key, Unit::device_defined, Unit::device_defined});
  channel_list.push_back({"count6_startup_flags", Unit::dimensionless, Unit::dimensionless, false});
  return channel_list;
}

} // namespace edgesense
