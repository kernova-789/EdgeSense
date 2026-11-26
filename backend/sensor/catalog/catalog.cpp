#include "sensor/catalog/catalog.hpp"

#include <algorithm>
#include <stdexcept>

namespace edgesense {

std::string iio_device_name(const std::string &model, DeviceRole role) {
  return "ssf_mems_" + model + (role == DeviceRole::feature ? "" : "_" + std::string(device_role_name(role)));
}

const WaveformRoute &waveform_route(DeviceRole role) {
  static const WaveformRoute raw{DeviceRole::raw, "sensor_raw_capture", "sensor_alternating_raw_en",
      "raw_capture_status", "raw_manual_capture_status", "raw_capture_history",
      {{"in_accel_x", 16, true}, {"in_accel_y", 16, true}, {"in_accel_z", 16, true},
       {"in_count0_packet_sequence", 32, false}, {"in_count1_sample_index", 16, false},
       {"in_count2_batch_id", 64, false}, {"in_count3_source", 8, false}, {"in_timestamp", 64, true}}};
  static const WaveformRoute sound{DeviceRole::sound, "sensor_sound_capture", "sensor_alternating_sound_en",
      "sound_capture_status", "sound_manual_capture_status", "sound_capture_history",
      {{"in_count0_sound", 32, true}, {"in_count1_packet_sequence", 16, false}, {"in_count2_sample_index", 16, false},
       {"in_count3_batch_id", 64, false}, {"in_count4_source", 8, false}, {"in_timestamp", 64, true}}};
  if (role == DeviceRole::raw) return raw;
  if (role == DeviceRole::sound) return sound;
  throw std::invalid_argument("端点没有波形采集规范");
}



namespace {

// 追加公共状态、通道属性以及 feature/raw 扫描元数据。
void append_common_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::vector<FeatureChannelSpec> &channel_list);
// 追加某角色的 name、时钟和 buffer 状态属性。
// device_role 仅 "feature"/"raw"/"sound"，例 "raw"；生成 raw/name、raw/buffer/enable 等完整键。
void append_buffer_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   DeviceRole device_role);
// 追加一个扫描字段的开关、顺序和编码描述。
// device_role 如 "sound"；channel_base 如 "in_count0_sound"，不含 scan_elements/ 或 _type 等后缀。
void append_scan_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                 DeviceRole device_role,
                                 const std::string &channel_base);

// 两款型号共有的单轴特征；型号专属通道由各自函数追加。
void append_common_axis_channels(std::vector<FeatureChannelSpec> &channel_list, char axis);

// 构建 XYZ 的温度、共用单轴特征和位移通道。
std::vector<FeatureChannelSpec> xyz_channels() {
  std::vector<FeatureChannelSpec> channel_list{{"temp", Unit::milli_celsius, Unit::celsius}};
  for (const char axis : std::string("xyz")) {
    append_common_axis_channels(channel_list, axis);
    // 轴名字符串仅 "x"/"y"/"z"，如 "x"；用来组合位移或通道属性名，不带 in_ 前缀。
    const std::string axis_name(1, axis);
    channel_list.push_back({"distance_" + axis_name + "_peak_to_peak",
                            Unit::distance, Unit::micrometres});
  }
  return channel_list;
}

// XYZ 使用公共属性描述，不声明 XYZS 专有声音/升级入口。
std::vector<AttributeSpec> xyz_attributes(const std::vector<FeatureChannelSpec> &channels) {
  std::vector<AttributeSpec> attribute_list;
  append_common_attribute_specs(attribute_list, channels);
  return attribute_list;
}

// 构建 XYZS 的共用、高低频、声音特征及运行标志通道。
std::vector<FeatureChannelSpec> xyzs_channels() {
  std::vector<FeatureChannelSpec> channel_list{{"temp", Unit::milli_celsius, Unit::celsius}};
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
std::vector<AttributeSpec> xyzs_attributes(const std::vector<FeatureChannelSpec> &channels) {
  std::vector<AttributeSpec> attribute_list;
  append_common_attribute_specs(attribute_list, channels);
  for (const auto *attribute_path : {"sensor_alternating_sound_en", "sensor_sound_duration_ms"})
    attribute_list.push_back({DeviceRole::feature, attribute_path, AttributeAccess::read_write,
                              false, AttributeReadPolicy::periodic});
  for (const auto *attribute_path : {"sensor_parameter_switch", "sensor_firmware_version"})
    attribute_list.push_back({DeviceRole::feature, attribute_path, AttributeAccess::read_only,
                              false, AttributeReadPolicy::slow});
  attribute_list.push_back({DeviceRole::feature, "sensor_feature_enable", AttributeAccess::read_write,
                            false, AttributeReadPolicy::slow});
  attribute_list.push_back({DeviceRole::feature, "sensor_firmware_update_status", AttributeAccess::read_only,
                            false, AttributeReadPolicy::periodic});
  for (const auto *attribute_path : {"sensor_sound_capture", "sensor_firmware_update"})
    attribute_list.push_back({DeviceRole::feature, attribute_path, AttributeAccess::write_only,
                              false, AttributeReadPolicy::never});

  const auto &sound_route = waveform_route(DeviceRole::sound);
  append_buffer_attribute_specs(attribute_list, DeviceRole::sound);
  attribute_list.push_back({DeviceRole::sound, "sampling_frequency", AttributeAccess::read_only,
                            false, AttributeReadPolicy::session});
  attribute_list.push_back({DeviceRole::sound, "sound_batch_samples", AttributeAccess::read_only,
                            false, AttributeReadPolicy::session});
  for (const auto *name : {sound_route.status, sound_route.manual_status, sound_route.history})
    attribute_list.push_back({DeviceRole::sound, name, AttributeAccess::read_only,
                              false, AttributeReadPolicy::periodic});
  for (const auto &field : sound_route.fields)
    append_scan_attribute_specs(attribute_list, DeviceRole::sound, field.name);
  return attribute_list;
}

using Access = AttributeAccess;
using Policy = AttributeReadPolicy;

AttributeProfile make_profile(std::vector<AttributeSpec> specs) {
  AttributeProfile profile;
  for (auto &spec : specs) {
    const auto key = attribute_key(spec.device_role, spec.attribute_path);
    if (!profile.emplace(key, std::move(spec)).second)
      throw std::logic_error("重复的属性规范: " + key);
  }
  return profile;
}
struct ModelProfile {
  std::vector<FeatureChannelSpec> channels;
  AttributeProfile attributes;
};

const std::map<std::string, ModelProfile> &model_profiles() {
  static const auto profiles = [] {
    auto xyz = xyz_channels();
    auto xyzs = xyzs_channels();
    auto xyz_specs = make_profile(xyz_attributes(xyz));
    auto xyzs_specs = make_profile(xyzs_attributes(xyzs));
    return std::map<std::string, ModelProfile>{
        {"xyz", {std::move(xyz), std::move(xyz_specs)}},
        {"xyzs", {std::move(xyzs), std::move(xyzs_specs)}}};
  }();
  return profiles;
}

// 为一个扫描字段添加 _en、_index、_type 的读取约定。
// device_role 例 "sound"；channel_base 例 "in_count0_sound"，生成 scan_elements/in_count0_sound_en 等相对路径。
void append_scan_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                 DeviceRole device_role,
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
                                   DeviceRole device_role) {
  attribute_list.push_back({device_role, "name", Access::read_only, false, Policy::session});
  attribute_list.push_back({device_role, "current_timestamp_clock",
                            Access::read_write, false, Policy::periodic});
  for (const auto *attribute_path : {"buffer/enable", "buffer/length", "buffer/watermark"})
    attribute_list.push_back({device_role, attribute_path,
                              Access::read_write, false, Policy::periodic});
}

// 组合公共状态、测量属性以及 feature/raw 的扫描与缓冲描述。
void append_common_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::vector<FeatureChannelSpec> &channel_list) {
  const std::vector<AttributeSpec> common_attributes{
      {DeviceRole::feature, "sensor_online", Access::read_only, true, Policy::periodic},
      {DeviceRole::feature, "sensor_sample_age_ms", Access::read_only, true, Policy::periodic},
      {DeviceRole::feature, "sensor_acquisition_mode", Access::read_write, true, Policy::periodic},
      {DeviceRole::feature, "sensor_acquisition_status", Access::read_only, false, Policy::periodic},
      {DeviceRole::feature, "sensor_alternating_feature_en", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_alternating_raw_en", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_acquisition_mode_available", Access::read_only, false, Policy::session},
      {DeviceRole::feature, "sensor_poll_interval_ms", Access::read_only, false, Policy::periodic},
      {DeviceRole::feature, "sensor_raw_batch_samples", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_raw_batch_samples_available", Access::read_only, false, Policy::session},
      {DeviceRole::feature, "sensor_feature_capture", Access::write_only, false, Policy::never},
      {DeviceRole::feature, "sensor_raw_capture", Access::write_only, false, Policy::never},
      {DeviceRole::feature, "sensor_raw_duration_ms", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_feature_duration_ms", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_poll_mode", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_poll_mode_available", Access::read_only, false, Policy::session},
      {DeviceRole::feature, "sensor_poll_fixed_interval_ms", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_poll_min_interval_ms", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_poll_max_interval_ms", Access::read_write, false, Policy::periodic},
      {DeviceRole::feature, "sensor_baudrate", Access::read_write, false, Policy::slow},
      {DeviceRole::feature, "sensor_baudrate_available", Access::read_only, false, Policy::session},
      {DeviceRole::feature, "sensor_sampling_rate_index", Access::read_write, false, Policy::slow},
      {DeviceRole::feature, "sensor_sampling_rate_index_available", Access::read_only, false, Policy::session},
      {DeviceRole::feature, "sensor_sampling_frequency", Access::read_only, false, Policy::slow},
      {DeviceRole::feature, "sensor_sampling_length_index", Access::read_write, false, Policy::slow},
      {DeviceRole::feature, "sensor_modbus_crc_rejected_candidates", Access::read_only, false, Policy::periodic},
      {DeviceRole::feature, "sensor_modbus_crc_valid_candidates", Access::read_only, false, Policy::periodic},
  };
  attribute_list.insert(attribute_list.end(), common_attributes.begin(), common_attributes.end());

  append_buffer_attribute_specs(attribute_list, DeviceRole::feature);
  // 只为该型号真实测量通道生成有限的属性名，不递归扫描未知 sysfs 文件。
  for (const auto &channel : channel_list) {
    const auto channel_base = "in_" + channel.channel_name;
    attribute_list.push_back({DeviceRole::feature, channel_base + "_raw",
                              Access::read_only, true, Policy::periodic});
    if (channel.has_scale)
      attribute_list.push_back({DeviceRole::feature, channel_base + "_scale",
                                Access::read_only, true, Policy::periodic});
    attribute_list.push_back({DeviceRole::feature, channel_base + "_offset",
                              Access::read_only, false, Policy::periodic});
    append_scan_attribute_specs(attribute_list, DeviceRole::feature, channel_base);
  }
  append_scan_attribute_specs(attribute_list, DeviceRole::feature, "in_timestamp");

  const auto &raw_route = waveform_route(DeviceRole::raw);
  append_buffer_attribute_specs(attribute_list, DeviceRole::raw);
  for (const auto *name : {raw_route.status, raw_route.manual_status, raw_route.history})
    attribute_list.push_back({DeviceRole::raw, name, Access::read_only, false, Policy::periodic});
  const auto &raw_fields = raw_route.fields;
  for (std::size_t axis = 0; axis < 3; ++axis)
    attribute_list.push_back({DeviceRole::raw, std::string(raw_fields[axis].name) + "_scale",
                              Access::read_only, false, Policy::session});
  for (const auto &field : raw_fields)
    append_scan_attribute_specs(attribute_list, DeviceRole::raw, field.name);
}

// 通过型号注册表取得固定描述，不在采集流程中堆叠型号分支。
// model_name 仅 "xyz"/"xyzs"，如 "xyzs"；返回对应静态规范，不使用动态 IIO 编号。
} // namespace

const AttributeProfile &attributes_for_model(const std::string &model_name) {
  return model_profiles().at(model_name).attributes;
}

bool model_supports_role(const std::string &model, DeviceRole role) {
  const auto &profiles = model_profiles();
  const auto match = profiles.find(model);
  if (match == profiles.end()) return false;
  const auto &profile = match->second.attributes;
  return std::any_of(profile.begin(), profile.end(), [role](const auto &entry) {
    return entry.second.device_role == role;
  });
}

bool model_supports_mode(const std::string &model, const std::string &mode) {
  if (!model_supports_role(model, DeviceRole::feature)) return false;
  if (mode == "sound") return model_supports_role(model, DeviceRole::sound);
  const auto &modes = acquisition_modes();
  return std::find(modes.begin(), modes.end(), mode) != modes.end();
}

bool model_supports_feature_enable(const std::string &model) { return model == "xyzs"; }

bool model_supports_ota(const std::string &model) { return model == "xyzs"; }

std::size_t model_max_raw_samples(const std::string &model) {
  return model == "xyzs" ? 32768u : (model == "xyz" ? 1024u : 0u);
}

bool raw_sample_count_valid(std::int64_t count) {
  return count >= 1024 && count <= 32768 && (count & (count - 1)) == 0;
}

const std::array<const char *, 5> &acquisition_modes() {
  static constexpr std::array<const char *, 5> modes{"feature", "raw", "sound", "alternating", "off"};
  return modes;
}

const std::array<const char *, 2> &poll_modes() {
  static constexpr std::array<const char *, 2> modes{"fixed", "adaptive"};
  return modes;
}

const std::array<double, 10> &sampling_frequencies_hz() {
  static constexpr std::array<double, 10> frequencies{
      533.34, 888.9, 1066.68, 1333.35, 2666.7, 2963.0, 5333.4, 8889.0, 13333.5, 26667.0};
  return frequencies;
}

const std::array<std::uint32_t, 6> &sampling_lengths_samples() {
  static constexpr std::array<std::uint32_t, 6> lengths{1024, 2048, 4096, 8192, 16384, 32768};
  return lengths;
}

const std::array<std::uint32_t, 17> &supported_baudrates() {
  static constexpr std::array<std::uint32_t, 17> baudrates{
      2400, 4800, 9600, 19200, 38400, 57600, 115200, 128000,
      230400, 256000, 460800, 500000, 512000, 600000, 750000, 921600, 1000000};
  return baudrates;
}

const std::array<const char *, 5> &supported_timestamp_clocks() {
  static constexpr std::array<const char *, 5> clocks{
      "realtime", "monotonic", "monotonic_raw", "boottime", "tai"};
  return clocks;
}

const std::array<FeatureEnableBitSpec, 6> &feature_enable_bits() {
  static constexpr std::array<FeatureEnableBitSpec, 6> bits{{
      {"accelXHighFreqRms", 32},
      {"accelYHighFreqRms", 16},
      {"accelZHighFreqRms", 8},
      {"velocityXLowFreqRms", 4},
      {"velocityYLowFreqRms", 2},
      {"velocityZLowFreqRms", 1},
  }};
  return bits;
}

std::optional<std::pair<std::string, DeviceRole>> match_iio_device(const std::string &name) {
  for (const auto &model : model_profiles()) {
    for (const auto role : device_roles) {
      if (name == iio_device_name(model.first, role) && model_supports_role(model.first, role))
        return std::pair{model.first, role};
    }
  }
  return std::nullopt;
}

// 合并已知型号的描述，供能力输出明确标示不支持项。
const AttributeProfile &all_attribute_specs() {
  static const auto combined_attributes = [] {
    AttributeProfile unique_attributes;
    for (const auto &model : model_profiles())
      for (const auto &attribute : model.second.attributes)
        unique_attributes.emplace(attribute);
    return unique_attributes;
  }();
  return combined_attributes;
}

namespace {
// 追加指定轴的加速度、速度和峭度共用通道。
void append_common_axis_channels(std::vector<FeatureChannelSpec> &channel_list, char axis) {
  // 将轴字符转成单字母字符串，例如 axis='x' 得到 "x"，用于生成 "accel_x_rms" 等名称。
  const std::string axis_name(1, axis);
  for (const auto *feature_kind : {"rms", "peak", "peak_to_peak"})
    channel_list.push_back({"accel_" + axis_name + "_" + feature_kind,
                            Unit::acceleration, Unit::acceleration});
  channel_list.push_back({"velocity_" + axis_name + "_rms",
                          Unit::velocity, Unit::millimetres_per_second});
  channel_list.push_back({"index_" + axis_name + "_kurtosis",
                          Unit::dimensionless, Unit::dimensionless});
}

} // namespace

// 查找型号通道表；表仅描述名称和单位，不执行设备访问。
// model_name 仅 "xyz"/"xyzs"，例 "xyzs"；使用未知型号会由表查询失败，不自动回退。
const std::vector<FeatureChannelSpec> &feature_channels_for_model(const std::string &model_name) {
  return model_profiles().at(model_name).channels;
}

} // namespace edgesense
