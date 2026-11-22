#pragma once

#include "common/result.hpp"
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
  int baud_rate = 128000;      // 期望串口速率，bit/s。
  double sample_rate_hz = 5333.4; // 期望传感器采样率，Hz。
  std::string revision = "1"; // load_config 自动生成 "cfg-" 加十六进制配置指纹，例 "cfg-9ab7d2"；"1" 是直接构造的默认值，不是固件号。
};

// 服务配置；启动时加载，供发现、采集和 HTTP 共用。
struct Config {
  std::filesystem::path iio_root = "/sys/bus/iio/devices"; // IIO 属性根目录。
  std::filesystem::path web_root;         // 静态网页目录；默认空。
  std::string host = "127.0.0.1"; // 配置填写 HTTP 绑定主机；例 "127.0.0.1"（本机）或 "0.0.0.0"（所有 IPv4 接口），不带 http:// 或端口。
  int port = 8080;                        // HTTP 端口，不是传感器接口标签。
  int poll_interval_ms = 1000;            // 每轮读取后的等待时间，不是采样率。
  int stale_after_ms = 15000;             // 输入过期门限，ms。
  bool enable_sound_capture = false;      // 仅显式启用声音单批动作，其余写操作仍关闭。
  std::vector<std::string> cors_origins; // 配置填 origin 列表，例 {"http://localhost:5173"}；最多 8 项，只含协议/主机/可选端口，无路径或通配符；空列表不放行跨域。
  std::vector<SensorConfig> sensors;      // 需要管理的传感器配置列表。
};

// IIO 端点角色，不表示后端已经实现该路线的数据消费者。
enum class DeviceRole { feature, raw, sound };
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

inline const std::filesystem::path &role_path(const DeviceMapping &mapping, DeviceRole role) {
  switch (role) {
  case DeviceRole::feature: return mapping.feature_path;
  case DeviceRole::raw: return mapping.raw_path;
  case DeviceRole::sound: return mapping.sound_path;
  }
  return mapping.feature_path;
}

} // namespace edgesense
