#pragma once

#include "domain/types.hpp"

namespace edgesense {

// 驱动接口的访问方式；服务是否允许动作还需要单独检查能力。
enum class AttributeAccess {
  read_only,  // 只读状态或常量。
  read_write, // 可读写设置，日常观察只进行读取。
  write_only  // 只写命令，不能当作普通属性读取。
};
// 属性观察的刷新频率，与任务触发互相独立。
enum class AttributeReadPolicy {
  periodic, // 每轮观察读取。
  session,  // 成功后按设备身份缓存。
  slow,     // 成功后低频刷新，当前间隔 30 秒。
  never     // 不读取，只探测命令入口存在性。
};

// 程序启动前就定死的静态约定
// 一项 sysfs 属性的读取约定；不同于保存实际读取结果的 Attribute。
struct AttributeSpec {
  DeviceRole device_role; // 仅 "feature"/"raw"/"sound"；例 "sound"，不是绝对路径，也不是 IIO 的 name。
  std::string attribute_path; // 角色目录内的相对路径，例 "buffer/enable" 或 "scan_elements/in_timestamp_type"；不带 sound/ 前缀。
  AttributeAccess access;     // 驱动对该属性声明的访问方式。
  bool required = false;      // 是否为对应测量或核心状态所必需。
  AttributeReadPolicy read_policy = AttributeReadPolicy::periodic; // 读取调度规则。
};

// 属性键 → 静态规范；组合层提供生命周期覆盖读取器的不可变表。
using AttributeProfile = std::map<std::string, AttributeSpec>;

inline const char *attribute_access_name(AttributeAccess access) {
  switch (access) {
  case AttributeAccess::read_only: return "read";
  case AttributeAccess::read_write: return "readwrite";
  case AttributeAccess::write_only: return "write";
  }
  return "write";
}

inline const char *attribute_read_policy_name(AttributeReadPolicy policy) {
  switch (policy) {
  case AttributeReadPolicy::periodic: return "periodic";
  case AttributeReadPolicy::session: return "session";
  case AttributeReadPolicy::slow: return "slow";
  case AttributeReadPolicy::never: return "never";
  }
  return "never";
}

struct FeatureEnableBitSpec {
  const char *name;
  std::uint32_t mask;
};

// 静态驱动规格常量（与 mems_driver 型号表一一对应）。
inline constexpr std::uint32_t min_window_duration_ms = 100;
inline constexpr std::uint32_t max_window_duration_ms = 60000;
inline constexpr std::uint32_t min_poll_interval_ms = 100;
inline constexpr std::uint32_t max_poll_interval_ms = 60000;
inline constexpr std::uint32_t max_feature_enable_mask = 63;

// model 仅取型号短名 "xyz" 或 "xyzs"（不带 "ssf_mems_" 前缀）；mode 取采集模式名，例 "feature"、"raw"、"sound"、"alternating"、"off"。
const AttributeProfile &attributes_for_model(const std::string &model);
const AttributeProfile &all_attribute_specs();
bool model_supports_role(const std::string &model, DeviceRole role);
bool model_supports_mode(const std::string &model, const std::string &mode);
bool model_supports_feature_enable(const std::string &model);
bool model_supports_ota(const std::string &model);
std::size_t model_max_raw_samples(const std::string &model);
bool raw_sample_count_valid(std::int64_t count);

const std::array<const char *, 5> &acquisition_modes();
const std::array<const char *, 2> &poll_modes();
const std::array<double, 10> &sampling_frequencies_hz();
const std::array<std::uint32_t, 6> &sampling_lengths_samples();
const std::array<std::uint32_t, 17> &supported_baudrates();
const std::array<const char *, 5> &supported_timestamp_clocks();
const std::array<FeatureEnableBitSpec, 6> &feature_enable_bits();

// 通道描述只说明属性名称及换算单位，不访问设备。
struct FeatureChannelSpec {
  std::string channel_name; // 型号表中的通道基本名，如 "temp"、"accel_x_rms"；读取器拼成 in_<此名>_raw。
  Unit iio_unit;            // 应用 scale/offset 后的 IIO 单位。
  Unit output_unit;         // 后端需要的单位。
  bool has_scale = true;    // 位字段等无 _scale 属性时设为 false。
};

struct WaveformField {
  const char *name; // scan_elements 通道基本名（不含 _en/_index/_type），例 "in_accel_x"、"in_count0_sound"、"in_timestamp"。
  unsigned bits;
  bool is_signed;
};

struct WaveformRoute {
  DeviceRole role;
  const char *trigger;            // feature 目录下的手动触发节点名，例 "sensor_raw_capture" 或 "sensor_sound_capture"。
  const char *alternating_enable; // feature 目录下的交替路线开关名，例 "sensor_alternating_raw_en" 或 "sensor_alternating_sound_en"。
  const char *status;             // 本波形角色目录下的综合状态节点名，例 "raw_capture_status" 或 "sound_capture_status"。
  const char *manual_status;      // 本波形角色目录下的手动状态节点名，例 "raw_manual_capture_status" 或 "sound_manual_capture_status"。
  const char *history;            // 本波形角色目录下的近期历史表节点名，例 "raw_capture_history" 或 "sound_capture_history"。
  std::vector<WaveformField> fields; // 驱动 _index 顺序，末尾五项为公共波形元字段。
};

// model_name/model 仅 "xyz" 或 "xyzs"；iio_device_name 返回 IIO name 节点值，例 "ssf_mems_xyzs" 或 "ssf_mems_xyzs_sound"。
// match_iio_device 传入 IIO name 文件文本（例 "ssf_mems_xyz_raw"），匹配成功返回 {型号短名, 角色}。
const std::vector<FeatureChannelSpec> &feature_channels_for_model(const std::string &model_name);
const WaveformRoute &waveform_route(DeviceRole role);
std::string iio_device_name(const std::string &model, DeviceRole role);
std::optional<std::pair<std::string, DeviceRole>> match_iio_device(const std::string &name);

} // namespace edgesense
