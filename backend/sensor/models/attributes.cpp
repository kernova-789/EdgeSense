#include "sensor/iio/attributes.hpp"

#include "sensor/models/attributes.hpp"
#include <map>
#include <stdexcept>
#include <utility>

namespace edgesense {
namespace {
using Access = AttributeAccess;
using Policy = AttributeReadPolicy;

AttributeProfile make_profile(std::vector<AttributeSpec> specs) {
  AttributeProfile profile;
  for (auto &spec : specs) {
    const auto key = spec.device_role + "/" + spec.attribute_path;
    if (!profile.emplace(key, std::move(spec)).second)
      throw std::logic_error("重复的属性规范: " + key);
  }
  return profile;
}
} // namespace

// 为一个扫描字段添加 _en、_index、_type 的读取约定。
// device_role 例 "sound"；channel_base 例 "in_count0_sound"，生成 scan_elements/in_count0_sound_en 等相对路径。
void append_scan_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                 const std::string &device_role,
                                 const std::string &channel_base) {
  const auto attribute_base = "scan_elements/" + channel_base;
  attribute_list.push_back({device_role, attribute_base + "_en",
                            Access::read_write, false, Policy::periodic});
  attribute_list.push_back({device_role, attribute_base + "_index",
                            Access::read_only, false, Policy::session});
  attribute_list.push_back({device_role, attribute_base + "_type",
                            Access::read_only, false, Policy::session});
}

// 添加角色名、时间戳时钟及缓冲状态的有限属性清单。
// device_role 为 "feature"/"raw"/"sound" 中之一，如 "raw"，不是设备目录或型号。
void append_buffer_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::string &device_role) {
  attribute_list.push_back({device_role, "name", Access::read_only, false, Policy::session});
  attribute_list.push_back({device_role, "current_timestamp_clock",
                            Access::read_write, false, Policy::periodic});
  for (const auto *attribute_path : {"buffer/enable", "buffer/length", "buffer/watermark"})
    attribute_list.push_back({device_role, attribute_path,
                              Access::read_write, false, Policy::periodic});
}

// 组合公共状态、测量属性以及 feature/raw 的扫描与缓冲描述。
void append_common_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::vector<Channel> &channel_list) {
  const std::vector<AttributeSpec> common_attributes{
      {"feature", "sensor_online", Access::read_only, true, Policy::periodic},
      {"feature", "sensor_sample_age_ms", Access::read_only, true, Policy::periodic},
      {"feature", "sensor_acquisition_mode", Access::read_write, true, Policy::periodic},
      {"feature", "sensor_acquisition_status", Access::read_only, false, Policy::periodic},
      {"feature", "sensor_alternating_feature_en", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_alternating_raw_en", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_acquisition_mode_available", Access::read_only, false, Policy::session},
      {"feature", "sensor_poll_interval_ms", Access::read_only, false, Policy::periodic},
      {"feature", "sensor_raw_batch_samples", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_raw_batch_samples_available", Access::read_only, false, Policy::session},
      {"feature", "sensor_raw_manual", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_raw_capture", Access::write_only, false, Policy::never},
      {"feature", "sensor_raw_duration_ms", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_feature_duration_ms", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_poll_mode", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_poll_mode_available", Access::read_only, false, Policy::session},
      {"feature", "sensor_poll_fixed_interval_ms", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_poll_min_interval_ms", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_poll_max_interval_ms", Access::read_write, false, Policy::periodic},
      {"feature", "sensor_baudrate", Access::read_write, false, Policy::slow},
      {"feature", "sensor_baudrate_available", Access::read_only, false, Policy::session},
      {"feature", "sensor_sampling_rate_index", Access::read_write, false, Policy::slow},
      {"feature", "sensor_sampling_rate_index_available", Access::read_only, false, Policy::session},
      {"feature", "sensor_sampling_frequency", Access::read_only, false, Policy::slow},
      {"feature", "sensor_sampling_length_index", Access::read_write, false, Policy::slow},
      {"feature", "sensor_modbus_crc_rejected_candidates", Access::read_only, false, Policy::periodic},
      {"feature", "sensor_modbus_crc_valid_candidates", Access::read_only, false, Policy::periodic},
  };
  attribute_list.insert(attribute_list.end(), common_attributes.begin(), common_attributes.end());

  append_buffer_attribute_specs(attribute_list, "feature");
  // 只为该型号真实测量通道生成有限的属性名，不递归扫描未知 sysfs 文件。
  for (const auto &channel : channel_list) {
    const auto channel_base = "in_" + channel.channel_name;
    attribute_list.push_back({"feature", channel_base + "_raw",
                              Access::read_only, true, Policy::periodic});
    if (channel.has_scale)
      attribute_list.push_back({"feature", channel_base + "_scale",
                                Access::read_only, true, Policy::periodic});
    attribute_list.push_back({"feature", channel_base + "_offset",
                              Access::read_only, false, Policy::periodic});
    append_scan_attribute_specs(attribute_list, "feature", channel_base);
  }
  append_scan_attribute_specs(attribute_list, "feature", "in_timestamp");

  append_buffer_attribute_specs(attribute_list, "raw");
  for (const auto *attribute_path : {
           "raw_active", "raw_publishing", "raw_packets", "raw_sequence_gaps", "raw_crc_errors",
           "raw_buffer_drops", "raw_sampling_frequency", "raw_drain_packets", "raw_drain_sequence_gaps",
           "raw_drain_crc_errors", "raw_start_wait_ms", "raw_link_mode", "raw_batches",
           "raw_batch_packets", "raw_batch_samples", "raw_ignored_bytes"})
    attribute_list.push_back({"raw", attribute_path, Access::read_only, false, Policy::periodic});
  for (const auto *axis : {"x", "y", "z"}) {
    const auto channel_base = std::string("in_accel_") + axis;
    attribute_list.push_back({"raw", channel_base + "_scale",
                              Access::read_only, false, Policy::session});
    append_scan_attribute_specs(attribute_list, "raw", channel_base);
  }
  // raw 设备没有逐点 _raw 文本属性，只有以下扫描字段。
  for (const auto *channel_base : {"in_count0_packet_sequence", "in_count1_sample_index", "in_timestamp"})
    append_scan_attribute_specs(attribute_list, "raw", channel_base);
}

// 通过型号注册表取得固定描述，不在采集流程中堆叠型号分支。
// model_name 仅 "xyz"/"xyzs"，如 "xyzs"；返回对应静态规范，不使用动态 IIO 编号。
const AttributeProfile &attributes_for_model(const std::string &model_name) {
  // 键是型号，如 "xyzs"；每张表内的键是完整属性键，如 "sound/buffer/enable"。
  static const std::map<std::string, AttributeProfile> attribute_tables{
      {"xyz", make_profile(xyz_attributes())}, {"xyzs", make_profile(xyzs_attributes())}};
  return attribute_tables.at(model_name);
}

// 合并已知型号的描述，供能力输出明确标示不支持项。
const AttributeProfile &all_attribute_specs() {
  static const auto combined_attributes = [] {
    AttributeProfile unique_attributes;
    // 循环字符串取 "xyz" 与 "xyzs"，用于合并已知规范；不是来自外部的任意型号名。
    for (const std::string model_name : {"xyz", "xyzs"})
      for (const auto &attribute : attributes_for_model(model_name))
        unique_attributes.emplace(attribute);
    return unique_attributes;
  }();
  return combined_attributes;
}

// 驱动访问方式枚举转为 API 文本。
const char *attribute_access_name(AttributeAccess access) {
  switch (access) {
  case Access::read_only: return "read";
  case Access::read_write: return "readwrite";
  case Access::write_only: return "write";
  }
  return "write";
}

// 刷新策略枚举转为 API 文本。
const char *attribute_read_policy_name(AttributeReadPolicy policy) {
  switch (policy) {
  case Policy::periodic: return "periodic";
  case Policy::session: return "session";
  case Policy::slow: return "slow";
  case Policy::never: return "never";
  }
  return "never";
}

} // namespace edgesense
