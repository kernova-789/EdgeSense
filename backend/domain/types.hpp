#pragma once

#include "domain/sound_contract.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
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

// 属性描述与本次设备状态；支持某属性不代表本阶段允许写入。
struct AttributeCapability {
  bool supported = false;       // 型号清单是否声明此属性。
  std::optional<bool> present;   // true 已读到/探测到，false 缺失，无值表示尚不能确认。
  std::string access;           // 驱动接口的 read/readwrite/write，不等于服务允许写入。
  std::string read_policy;      // periodic/session/slow/never，来自属性描述表。
  bool required = false;       // 是否为该测量或核心状态所需，局部缺失保留各自错误。
  std::string reason;          // 空字符串表示本次未发现问题，否则保存原因码。
};

// 驱动 sound_capture_status 的只读状态，不表示用户态已取得完整声音批次。
struct SoundStatus {
  bool active = false;                  // 驱动是否正在执行声音采集。
  std::uint32_t packets = 0;             // 最近一次采集收到的包数。
  std::uint32_t sequence_gaps = 0;       // 包序号异常计数。
  std::uint32_t crc_errors = 0;          // CRC 校验错误计数。
  std::uint32_t ignored_bytes = 0;       // 未被有效协议数据采用的字节数。
  std::uint32_t buffer_drops = 0;        // 驱动发布到 IIO buffer 时的丢弃计数。
  std::uint32_t captures = 0;            // 驱动累计完成次数，可回绕或因重启归零。
  std::int32_t error = 0;                // 驱动返回码，0 成功，负数为 errno。
};

// 一个声音任务独立保存的证据，不引用下一轮会被覆盖的 attributes。
struct SoundCaptureEvidence {
  std::string scan_layout;              // 本任务实际使用的扫描布局说明。
  std::string source_clock;             // 实际读回的 IIO 时间戳时钟，缺失时为 unknown。
  std::optional<SoundStatus> before_status; // 触发前驱动状态。
  std::optional<SoundStatus> after_status;  // 触发完成后的驱动状态。
  bool trigger_attempted = false;       // 是否已经进入触发步骤。
  bool trigger_succeeded = false;       // 同步触发写是否成功返回。
  std::size_t received_samples = 0;      // 收到的字节数折算出的记录数，不等于通过校验的点数。
  std::size_t received_bytes = 0;        // 实际收到的扫描字节数。
  std::vector<Error> cleanup_errors;     // 声音 Buffer 停止、设备核对或清理异常。
};

// 仅在完整性校验和 Buffer 清理均成功后发布；声音保持未标定的原始计数。
struct SoundBatch {
  std::string id;                       // 服务生成的批次 ID，不单独依赖驱动完成计数。
  std::string operation_id;             // 产生该批数据的任务 ID。
  std::string revision;                 // 采集时绑定的配置修订。
  std::string device_generation;        // 采集时绑定的设备代次。
  std::string at;                       // 服务确认完成的 UTC 时间，不是传感器采样起点。
  std::string source_clock;             // IIO 源时间戳所属时钟。
  double sample_rate = SoundHardwareContract::frequency; // 已核对的声音采样率，Hz。
  std::size_t expected_samples = SoundHardwareContract::batch_samples; // 固定批次点数。
  bool complete = true;                 // 发布时必须已通过全部完整性检查。
  std::vector<std::int32_t> samples;     // 顺序排列的未标定声音计数。
  std::int64_t first_iio_timestamp_ns = 0; // 第一条记录的主机 IIO 时间戳，ns。
  std::int64_t last_iio_timestamp_ns = 0;  // 最后一条记录的主机 IIO 时间戳，ns。
  SoundStatus quality;                  // 本任务最终驱动状态，作为质量证据。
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
  std::map<std::string, AttributeCapability> attribute_capabilities; // 型号约定与实际可用性。
  std::optional<SoundStatus> sound_status;           // 只读声音状态；未读取/格式错误时无值。
  std::shared_ptr<const SoundBatch> sound_batch;     // 最近有效批次；复制观察时共享不可变数据。
  std::string device_generation;                    // 本服务代次内的物理设备身份，重连后变化。
  bool sound_capture_busy = false;                 // 声音队列中有执行或等待任务。
  bool sound_capture_waiting_cleanup = false;        // 超时仍等待内核写返回，不能当作健康采集。
  bool cleanup_required = false;                  // 当前设备的声音 Buffer 清理尚未确认。
  std::chrono::steady_clock::time_point sound_batch_observed_at{}; // 独立声音批次的新鲜度基准。
  std::map<std::string, Measurement> measurements;   // 通道键 → 解析与换算结果。
  std::optional<Error> error;                       // 整轮发现、选择或状态错误。
  bool online = false;                             // 链路在线，不等于输入有效。
  std::optional<std::uint64_t> sample_age_ms;        // 驱动报告的样本年龄，ms。
  std::string acquisition_mode = "feature";         // raw / feature / alternating 策略。
  std::string acquisition_phase = "feature";        // 推断当前走 feature 或 raw 路线，不代表批次完整。
  std::string received_at;                          // 服务端形成本轮结果的 UTC 时间。
  std::string feature_at;                           // 所有通道共用的估算 UTC 时间，避免逐通道重复保存。
  std::chrono::steady_clock::time_point age_observed_at{}; // 样本年龄的单调计时基准。
};

// 将指定系统时间格式化为 UTC 字符串。
std::string iso_time(std::chrono::system_clock::time_point time);
// 取得当前系统时间并格式化为 UTC 字符串。
std::string utc_now();

} // namespace edgesense
