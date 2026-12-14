#pragma once

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace edgesense {

// 错误记录；业务错误与底层系统错误分开保存。
struct Error {
  std::string code; // 稳定错误码；例 "ENOENT"（节点缺失）、"invalid_decimal"（数字解析失败），由错误产生处设置。
  std::string message; // 可读错误说明；例 "不是有限的十进制数"；I/O 错误通常含实际属性路径。
  int system_errno = 0;      // 底层 errno；未附带系统错误时为 0。

  // 快捷构造通用业务逻辑错误。
  // code/message 分别填机器码与说明；例 Error::make("device_busy", "设备正在采集")，不把说明当错误码。
  static Error make(std::string code, std::string message, int system_errno = 0) {
    return {std::move(code), std::move(message), system_errno};
  }

  // 快捷构造系统 I/O 错误（内部自动封装 std::error_code）。
  // context 填失败操作或实际路径，例 "打开写属性 /sys/bus/iio/devices/iio:device2/buffer/enable"；系统错误说明自动追加。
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
// error_code/error_message 与 Error 字段同义；例 failure<int>("invalid_integer", "不是有效的十进制整数")。
Result<T> failure(std::string error_code, std::string error_message, int system_errno = 0) {
  return {std::nullopt, Error::make(std::move(error_code), std::move(error_message), system_errno)};
}

// 构造系统 I/O 失败 Result<T>：统一封装 std::error_code 说明并保留 errno。
template <typename T>
// context 是 I/O 上下文，例 "/sys/bus/iio/devices/iio:device0/in_temp_raw"；不填 "ENOENT" 代替路径。
Result<T> io_failure(const std::string &context, int system_errno = errno) {
  return failure<T>(Error::from_errno(context, system_errno));
}

// 文本结尾 NUL 处理策略：默认 strict 拒绝任意 NUL；newline_then_nul 仅剥离紧跟在 '\n' 后的单个末尾 '\0'，
// 用于兼容旧版 Linux 内核 sysfs（如 5.10 IIO 以 sizeof("realtime\n") 计入结尾空字节）。
enum class TextTermination { strict, newline_then_nul };

// 成功返回去首尾空白的非空文本，例文件内容 "2500\n" 得到 "2500"；也可读完整 JSON 配置；失败返回 Error。
Result<std::string> read_text_file(const std::filesystem::path &path,
    TextTermination termination = TextTermination::strict);
// 读取已打开的文本描述符，调用方继续负责其生命周期。
Result<std::string> read_text_fd(int fd, const std::filesystem::path &path,
    TextTermination termination = TextTermination::strict);
// text 填完整十进制整数，例 "2500"、"-120"；不带单位、首尾空白或尾随文本，"2500abc" 会失败。
Result<std::int64_t> parse_integer(const std::string &text);
// text 填有限十进制数，例 "0.001"、"1.25e-3"；不接受单位、逗号小数、前导 +、NaN 或无穷大。
Result<double> parse_decimal(const std::string &text);

// 将指定系统时间格式化为 UTC 字符串。
// 返回 UTC、精确到秒，例 "2026-11-16T03:20:10Z"；Z 表示 UTC，不是北京时间或数值时间戳。
std::string format_utc_time(std::chrono::system_clock::time_point time);
// 取得当前系统时间并格式化为 UTC 字符串。
// 返回当前 UTC 文本，例 "2026-11-16T03:20:10Z"；无需调用方填写，也不用于计算超时。
std::string utc_now();
// 将系统时钟时间点转换为 Unix UTC 微秒。
std::int64_t to_utc_microseconds(std::chrono::system_clock::time_point time);
// 取得当前系统时钟对应的 Unix UTC 微秒。
std::int64_t utc_now_us();
// 解析形如 "YYYY-MM-DDTHH:MM:SSZ" 的秒级 UTC 字符串为 Unix UTC 微秒；iso_utc 例 "2026-11-16T03:20:10Z"。
std::optional<std::int64_t> parse_utc_microseconds(const std::string &iso_utc);
// 生成进程运行期 64 位小写十六进制随机标识，例 "9a3f01c8b4e27d10"，避免跨重启批次/任务键碰撞。
std::string generate_run_id();

enum class LogLevel { info = 0, warn = 1, error = 2, off = 3 };
// component 为模块标签，例 "collector"、"storage"、"monitor"；message 为可读日志内容。
void log_event(LogLevel level, std::string_view component, std::string_view message) noexcept;
inline void log_info(std::string_view component, std::string_view message) noexcept {
  log_event(LogLevel::info, component, message);
}
inline void log_warn(std::string_view component, std::string_view message) noexcept {
  log_event(LogLevel::warn, component, message);
}
inline void log_error(std::string_view component, std::string_view message) noexcept {
  log_event(LogLevel::error, component, message);
}

} // namespace edgesense
