#pragma once

#include "common/support.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace edgesense {

// 单只传感器的期望配置，不代表硬件已确认生效。
struct SensorConfig {
  std::string id; // 配置填写的稳定 ID；例 "sensor-1"；1～64 字节，仅 ASCII 字母/数字/连字符/下划线，各设备唯一。
  std::string name; // 配置填写的显示名称；例 "电机轴承温振声传感器"；1～256 字节，不含换行、制表符或 NUL。
  std::string port; // 配置填写的机壳接口标签；例 "RS485-1"；1～64 字节，各设备唯一，不填 "/dev/ttyS0"。
  std::string model; // 配置填写的预期型号；仅 "xyz" 或 "xyzs"，例 "xyzs"；不是 "ssf_mems_xyzs" 这样的 IIO 名称。
  std::string parent; // 配置填写物理父设备选择器；例 "serial0-0"，也可填 --discover 返回的完整父路径；不填 iio:deviceN。
  std::string revision = "1"; // load_config 自动生成 "cfg-" 加十六进制配置指纹，例 "cfg-9ab7d2"；"1" 是直接构造的默认值，不是固件号。
};

// 发现、周期观察和设备任务所需的配置。
enum class DeviceRole { feature, raw, sound };

struct CollectionConfig {
  std::filesystem::path iio_root = "/sys/bus/iio/devices"; // IIO 属性根目录。
  int poll_interval_ms = 1000;            // 每轮读取后的等待时间，不是采样率。
  int stale_after_ms = 15000;             // 输入过期门限，ms。
  bool enable_feature_capture = false;
  bool enable_raw_capture = false;
  bool enable_sound_capture = false;
  bool enable_configuration = false;
  bool capture_enabled(DeviceRole role) const {
    switch (role) {
    case DeviceRole::feature: return enable_feature_capture;
    case DeviceRole::raw: return enable_raw_capture;
    case DeviceRole::sound: return enable_sound_capture;
    }
    return false;
  }
  bool waveform_capture_enabled() const { return enable_raw_capture || enable_sound_capture; }
  bool writable() const {
    return enable_feature_capture || waveform_capture_enabled() || enable_configuration;
  }
  std::optional<std::size_t> sensor_index(const std::string &id) const {
    for (std::size_t i = 0; i < sensors.size(); ++i)
      if (sensors[i].id == id) return i;
    return std::nullopt;
  }
  std::vector<SensorConfig> sensors;      // 需要管理的传感器配置列表。
};

// 历史存储（EdgeSense Replay）运行配置；默认关闭以保持纯实时内存模式。
struct StorageConfig {
  bool enabled = false;
  std::filesystem::path directory;        // Replay 工作库目录（内含 replay.db）。
  std::filesystem::path export_directory; // 可选切片与在线备份输出根目录（限定 HTTP 导出边界）。
  std::uint64_t max_database_bytes = 1024ULL * 1024 * 1024;
  std::uint64_t min_free_bytes = 16ULL * 1024 * 1024;
  std::size_t max_block_bytes = 4u * 1024u * 1024u;
  std::size_t max_batch_bytes = 32u * 1024u * 1024u;
  std::optional<std::int64_t> retention_seconds;
  std::optional<std::int64_t> receipt_retention_seconds;
  int maintenance_interval_seconds = 300;
  std::size_t max_queue_batches = 256;
  std::size_t max_queue_bytes = 64u * 1024u * 1024u;
};


inline const char *device_role_name(DeviceRole role) {
  switch (role) {
  case DeviceRole::feature: return "feature";
  case DeviceRole::raw: return "raw";
  case DeviceRole::sound: return "sound";
  }
  return "unknown";
}

// 实际发现的 IIO 角色映射，按同一物理父设备配对。
struct DeviceMapping {
  std::string parent; // 发现过程生成的 canonical 物理父路径；示意 "/sys/devices/platform/serial0/serial0-0"，实际值以 --discover 为准，不手填简称。
  std::string model; // 从 IIO 名称识别；例 name="ssf_mems_xyzs_sound" 得到 "xyzs"；当前只会识别 "xyz"/"xyzs"。
  std::filesystem::path feature_path; // 特征设备目录。
  std::filesystem::path raw_path;     // 原始振动设备目录；与 Measurement::raw 数值区分。
  std::filesystem::path sound_path;   // 独立声音设备目录；未发现时为空。
  std::optional<Error> error;      // 重复角色、型号冲突等发现错误。
};

// path 填角色目录内相对路径，例 "in_temp_raw" 或 "buffer/enable"；返回完整属性键，例 "feature/in_temp_raw"。
inline std::string attribute_key(DeviceRole role, const std::string &path) {
  return std::string(device_role_name(role)) + "/" + path;
}

// 属性的动态记录；静态访问方式和刷新策略保留在型号表。
struct Attribute {
  std::optional<std::string> text; // 实际节点原文去首尾空白后的结果；例 sensor_online="1"、in_temp_raw="2500"；读取失败或仅探测为 nullopt。
  std::string read_at; // 读取尝试的 UTC 标记，例 "2026-11-16T03:20:10Z"；失败也记时，仅探测/未读为空串；自动填充。
  std::optional<Error> error;      // 读取、探测或解析失败原因。
  std::optional<bool> present;     // true 已确认存在，false 缺失，无值表示尚未确认。
};

// 属性键 → 动态记录；无记录表示尚未观察，不表示型号不支持。
// 可以包含不同时刻的缓存读回与节点探测结果，不保证同时采集。
// 键是 role/相对属性路径，例 "feature/in_temp_raw" 或 "sound/buffer/enable"；值为 Attribute，不用完整 sysfs 路径作键。
using AttributeObservations = std::map<std::string, Attribute>;

// 仅供需要有效文本的调用方使用，原始读数和错误仍保留在属性表中。
inline std::optional<std::string> attribute_text(const AttributeObservations &values, const std::string &key) {
  const auto it = values.find(key);
  if (it == values.end() || it->second.error) return std::nullopt;
  return it->second.text;
}

inline constexpr std::array device_roles{DeviceRole::feature, DeviceRole::raw, DeviceRole::sound};

// 支持波形采集的端点角色集合。
inline constexpr std::array waveform_roles{DeviceRole::raw, DeviceRole::sound};

// 返回波形角色在 waveform_roles 中的顺序下标（raw → 0，sound → 1）；非波形角色（如 feature）返回 nullopt。
inline constexpr std::optional<std::size_t> waveform_role_ordinal(DeviceRole role) noexcept {
  for (std::size_t idx = 0; idx < waveform_roles.size(); ++idx) {
    if (waveform_roles[idx] == role) return idx;
  }
  return std::nullopt;
}

// 返回 DeviceRole 在 device_roles 中的顺序下标，确保多角色数组按固定顺序索引。
inline constexpr std::size_t role_ordinal(DeviceRole role) noexcept {
  for (std::size_t idx = 0; idx < device_roles.size(); ++idx) {
    if (device_roles[idx] == role) return idx;
  }
  return 0;
}

template <typename Mapping>
decltype(auto) role_path(Mapping &mapping, DeviceRole role) {
  switch (role) {
  case DeviceRole::feature: return (mapping.feature_path);
  case DeviceRole::raw: return (mapping.raw_path);
  case DeviceRole::sound: return (mapping.sound_path);
  }
  return (mapping.feature_path);
}

// 单位标识；实际物理量换算由 sensor/feature 模块完成。
enum class Unit {
  milli_celsius,          // 毫摄氏度。
  celsius,                // 摄氏度。
  acceleration,           // m/s²。
  gravity,                // 以标准重力加速度为基准的 g。
  velocity,               // m/s。
  millimetres_per_second, // mm/s。
  distance,               // m。
  micrometres,            // µm。
  dimensionless,          // 无量纲指标或位字段。
  device_defined          // 自定义通道，物理单位尚未确认。
};

// 一次完整换算的结果，同时保留 IIO 值与业务值；各成员需初始化。
struct Quantity {
  double iio_value;     // (raw + offset) × scale 得到的 IIO 值。
  Unit iio_unit;        // IIO 层单位。
  double output_value; // 转换为后端目标单位后的数值。
  Unit output_unit;    // 后端目标单位。
};

// 返回单位的显示符号。
inline const char *unit_symbol(Unit unit) {
  switch (unit) {
  case Unit::milli_celsius: return "m°C";
  case Unit::celsius: return "°C";
  case Unit::acceleration: return "m/s²";
  case Unit::gravity: return "g";
  case Unit::velocity: return "m/s";
  case Unit::millimetres_per_second: return "mm/s";
  case Unit::distance: return "m";
  case Unit::micrometres: return "µm";
  case Unit::dimensionless: return "1";
  case Unit::device_defined: return "device-defined";
  }
  return "unknown";
}

} // namespace edgesense
