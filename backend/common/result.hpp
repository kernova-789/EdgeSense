#pragma once

#include <cerrno>
#include <optional>
#include <string>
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

} // namespace edgesense
