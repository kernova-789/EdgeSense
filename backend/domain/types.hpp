#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace edgesense {

// 错误记录；业务错误与底层系统错误分开保存。
struct Error {
  std::string code;           // 程序可识别的错误代码。
  std::string message;        // 供用户或日志阅读的说明。
  int system_errno = 0;      // 底层 errno；未附带系统错误时为 0。
};

// 函数返回结果：约定成功填 data，失败填 error；类型本身不强制互斥。
template <typename T> struct Result {
  std::optional<T> data;      // 成功数据；与属性文本、物理量数值区分。
  std::optional<Error> error; // 失败原因。
  // 条件判断只检查有没有结果，不检查结果数值是否为零。
  explicit operator bool() const { return data.has_value(); }
};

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
  std::vector<std::string> cors_origins;  // 允许跨域访问的网页 origin。
  std::vector<SensorConfig> sensors;      // 需要管理的传感器配置列表。
};

// 实际发现的 IIO 角色映射，按同一物理父设备配对。
struct DeviceMapping {
  std::string parent;              // 解析后的实际父设备完整路径。
  std::string model;               // 由已识别 IIO 名称得到的型号。
  std::filesystem::path feature_path; // 特征设备目录。
  std::filesystem::path raw_path;     // 原始振动设备目录；与 Measurement::raw 数值区分。
  std::filesystem::path sound_path;   // 独立声音设备目录；未发现时为空。
  std::optional<Error> error;      // 重复角色、型号冲突等发现错误。
};

// 一次 sysfs 属性读取记录；文本尚未解析或换算。
struct Attribute {
  std::optional<std::string> text; // 属性文本；失败时无值。
  std::string read_at;            // 本次读取尝试的 UTC 时间，失败时也记录。
  std::optional<Error> error;      // 属性读取失败原因。
};

// 单通道读数；换算失败时仍可保留已取得的原始证据。
// 通道时间统一使用所属 Observation::feature_at，不在每个通道重复存储。
struct Measurement {
  std::optional<std::int64_t> raw;    // 已解析的原始整数，允许负温度。
  std::optional<double> scale;        // 原始值到 IIO 单位的缩放比例。
  std::optional<double> offset;       // 先加偏移再缩放；当前属性缺失时按 0。
  std::optional<Quantity> quantity;   // 检查与换算成功后的物理量。
  std::optional<Error> error;         // 本通道读取、解析或换算的问题。
};

// 单只传感器一轮观察的汇总；逐项 sysfs 读取不保证同轮采样。
// 当前通过相同索引与 Config::sensors 关联，不在此重复保存 sensorId。
struct Observation {
  std::optional<DeviceMapping> mapping;              // 本轮选中的实际设备。
  std::map<std::string, Attribute> attributes;       // 属性键 → 文本读取记录。
  std::map<std::string, Measurement> measurements;   // 通道键 → 解析与换算结果。
  std::optional<Error> error;                       // 整轮发现、选择或状态错误。
  bool online = false;                             // 链路在线，不等于输入有效。
  std::optional<std::uint64_t> sample_age_ms;        // 驱动报告的样本年龄，ms。
  std::string acquisition_mode = "feature";         // raw / feature / alternating 策略。
  std::string acquisition_phase = "feature";        // 观测路线，不保证已有有效批次。
  std::string received_at;                          // 服务端形成本轮结果的 UTC 时间。
  std::string feature_at;                           // 所有通道共用的估算 UTC 时间，避免逐通道重复保存。
  std::chrono::steady_clock::time_point age_observed_at{}; // 样本年龄的单调计时基准。
};

// 格式化指定系统时间，或取得当前系统时间；返回 UTC 字符串。
std::string iso_time(std::chrono::system_clock::time_point time);
std::string utc_now();

} // namespace edgesense
