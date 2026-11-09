#pragma once

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace edgesense {

// 错误记录；业务错误与底层系统错误分开保存。
struct Error {
  std::string code;           // 程序可识别的错误代码。
  std::string message;        // 供用户或日志阅读的说明。
  int system_errno = 0;      // 底层 errno；未附带系统错误时为 0。

  // 快捷构造通用业务逻辑错误。
  static Error make(std::string code, std::string message, int system_errno = 0) {
    return {std::move(code), std::move(message), system_errno};
  }

  // 快捷构造系统 I/O 错误（内部自动封装 std::error_code）。
  static Error from_errno(const std::string &context, int number = errno,
                          const char *default_code = "io_error") {
    const char *code = default_code;
    switch (number) {
    case ENOENT: code = "ENOENT"; break;
    case ENODEV: code = "ENODEV"; break;
    case ENODATA: code = "ENODATA"; break;
    case EACCES: code = "EACCES"; break;
    case EBUSY: code = "EBUSY"; break;
    case EINTR: code = "EINTR"; break;
    case ETIMEDOUT: code = "ETIMEDOUT"; break;
    default: code = default_code; break;
    }
    return {code, context + ": " + std::error_code(number, std::generic_category()).message(), number};
  }
};

// 函数返回结果：约定成功填 data，失败填 error；类型本身不强制互斥。
template <typename T> struct Result {
  std::optional<T> data;      // 成功数据；与属性文本、物理量数值区分。
  std::optional<Error> error; // 失败原因。
  // 条件判断只检查有没有结果，不检查结果数值是否为零。
  explicit operator bool() const { return data.has_value(); }
};

// 构造已有 Error 的失败 Result<T>。
template <typename T>
Result<T> failure(Error error) {
  return {std::nullopt, std::move(error)};
}

// 构造业务逻辑失败 Result<T>：data 无值，error 保存业务原因及可选 errno。
template <typename T>
Result<T> failure(std::string error_code, std::string error_message, int system_errno = 0) {
  return {std::nullopt, Error::make(std::move(error_code), std::move(error_message), system_errno)};
}

// 构造系统 I/O 失败 Result<T>：统一封装 std::error_code 说明并保留 errno。
template <typename T>
Result<T> io_failure(const std::string &context, int system_errno = errno) {
  return failure<T>(Error::from_errno(context, system_errno));
}

// 单位标识；实际换算由 units.cpp 完成。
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

// 单只传感器的期望配置，不代表硬件已确认生效。
struct SensorConfig {
  std::string id;              // 稳定业务 ID，不随 IIO 编号变化。
  std::string name;            // 用户可修改的显示名称。
  std::string port;            // 机壳接口标签，如 RS485-1。
  std::string model;           // 预期驱动型号：xyzs / xyz。
  std::string parent;          // 完整 canonical 父路径或无歧义 serdev 名称。
  int baud_rate = 128000;      // 期望串口速率，bit/s。
  double sample_rate = 5333.4; // 期望传感器采样率，Hz。
  std::string revision = "1";  // 配置变化标识，不是固件版本。
};

// 服务配置；启动时加载，供发现、采集和 HTTP 共用。
struct Config {
  std::filesystem::path iio_root = "/sys/bus/iio/devices"; // IIO 属性根目录。
  std::filesystem::path web_root;         // 静态网页目录；默认空。
  std::string host = "127.0.0.1";          // HTTP 监听地址。
  int port = 8080;                        // HTTP 端口，不是传感器接口标签。
  int poll_interval_ms = 1000;            // 每轮读取后的等待时间，不是采样率。
  int stale_after_ms = 15000;             // 输入过期门限，ms。
  bool enable_sound_capture = false;      // 仅显式启用声音单批动作，其余写操作仍关闭。
  std::vector<std::string> cors_origins;  // 允许跨域访问的网页 origin。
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
  std::string parent;              // 解析后的实际父设备完整路径。
  std::string model;               // 由已识别 IIO 名称得到的型号。
  std::filesystem::path feature_path; // 特征设备目录。
  std::filesystem::path raw_path;     // 原始振动设备目录；与 Measurement::raw 数值区分。
  std::filesystem::path sound_path;   // 独立声音设备目录；未发现时为空。
  std::optional<Error> error;      // 重复角色、型号冲突等发现错误。
};

// 属性的动态记录；静态访问方式和刷新策略保留在型号表。
struct Attribute {
  std::optional<std::string> text; // 属性文本；失败时无值。
  std::string read_at;            // 实际读取尝试的 UTC 时间；仅探测或未读取时为空。
  std::optional<Error> error;      // 读取、探测或解析失败原因。
  std::optional<bool> present;     // true 已确认存在，false 缺失，无值表示尚未确认。
};

// 属性键 → 动态记录；无记录表示尚未观察，不表示型号不支持。
// 可以包含不同时刻的缓存读回与节点探测结果，不保证同时采集。
using AttributeObservations = std::map<std::string, Attribute>;

inline const std::filesystem::path &role_path(const DeviceMapping &mapping, DeviceRole role) {
  switch (role) {
  case DeviceRole::feature: return mapping.feature_path;
  case DeviceRole::raw: return mapping.raw_path;
  case DeviceRole::sound: return mapping.sound_path;
  }
  return mapping.feature_path;
}

// 将指定系统时间格式化为 UTC 字符串。
std::string iso_time(std::chrono::system_clock::time_point time);
// 取得当前系统时间并格式化为 UTC 字符串。
std::string utc_now();

} // namespace edgesense
