#include "sensor/models/channels.hpp"
#include "sensor/models/attributes.hpp"
#include "domain/sound_contract.hpp"

namespace edgesense {

// 构建 XYZS 的共用、高低频、声音特征及运行标志通道。
std::vector<Channel> xyzs_channels() {
  std::vector<Channel> channel_list{{"temp", Unit::milli_celsius, Unit::celsius}};
  for (const char axis : std::string("xyz")) {
    append_common_axis_channels(channel_list, axis);
    // 轴名字符串仅 "x"/"y"/"z"，如 "x"；用来组合位移或通道属性名，不带 in_ 前缀。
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

// 在公共属性上增补 XYZS 专有设置、固件状态和 sound 角色。
std::vector<AttributeSpec> xyzs_attributes() {
  std::vector<AttributeSpec> attribute_list;
  append_common_attribute_specs(attribute_list, xyzs_channels());
  for (const auto *attribute_path : {"sensor_alternating_sound_en", "sensor_sound_duration_ms"})
    attribute_list.push_back({"feature", attribute_path, AttributeAccess::read_write,
                              false, AttributeReadPolicy::periodic});
  for (const auto *attribute_path : {"sensor_parameter_switch", "sensor_firmware_version"})
    attribute_list.push_back({"feature", attribute_path, AttributeAccess::read_only,
                              false, AttributeReadPolicy::slow});
  attribute_list.push_back({"feature", "sensor_feature_enable", AttributeAccess::read_write,
                            false, AttributeReadPolicy::slow});
  attribute_list.push_back({"feature", "sensor_firmware_update_status", AttributeAccess::read_only,
                            false, AttributeReadPolicy::periodic});
  for (const auto *attribute_path : {"sensor_sound_capture", "sensor_firmware_update"})
    attribute_list.push_back({"feature", attribute_path, AttributeAccess::write_only,
                              false, AttributeReadPolicy::never});

  append_buffer_attribute_specs(attribute_list, "sound");
  attribute_list.push_back({"sound", "sampling_frequency", AttributeAccess::read_only,
                            false, AttributeReadPolicy::session});
  attribute_list.push_back({"sound", "sound_batch_samples", AttributeAccess::read_only,
                            false, AttributeReadPolicy::session});
  attribute_list.push_back({"sound", "sound_capture_status", AttributeAccess::read_only,
                            false, AttributeReadPolicy::periodic});
  for (const auto *channel_base : SoundHardwareContract::channels)
    append_scan_attribute_specs(attribute_list, "sound", channel_base);
  return attribute_list;
}

} // namespace edgesense
