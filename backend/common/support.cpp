#include "common/support.hpp"

#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <ctime>
#include <fcntl.h>
#include <iomanip>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace edgesense {
namespace {

// 只去掉首尾的空格、制表符和换行，不修改中间内容。
// text 是原始文本，如 " 2500\n"；返回 "2500"，全空白返回空串，调用方决定是否报错。
std::string trim(std::string text) {
  const auto first_non_whitespace = text.find_first_not_of(" \t\r\n");
  if (first_non_whitespace == std::string::npos) return {};
  return text.substr(
      first_non_whitespace,
      text.find_last_not_of(" \t\r\n") - first_non_whitespace + 1);
}

} // namespace

// 读取有长度上限的文本，返回原始错误；也供配置文件读取复用。
// 从文件路径中读出字符串内容
// 成功 data 例 "2500" 或完整配置 JSON；失败只返回 Error；底层路径必须是真实文件路径，不是 role/path 属性键。
Result<std::string> read_text_file(const std::filesystem::path &file_path) {
  // :: 指定全局 Linux 函数；只读、exec 时关闭。O_NONBLOCK 不等于读取超时。
  const int file_descriptor = ::open(file_path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (file_descriptor < 0) {
    // 后续函数可能改变 errno，先保存本次失败编号。
    const int system_errno = errno;
    return io_failure<std::string>(file_path.string(), system_errno);
  }
  // 局部 RAII 对象：函数提前返回或抛异常，也会自动关闭 fd。
  struct FileDescriptorGuard {
    int owned_fd; // 由这个守卫负责关闭的文件描述符。
    ~FileDescriptorGuard() { ::close(owned_fd); } // 正常返回或异常退出都会关闭。
  } descriptor_guard{file_descriptor};
  return read_text_fd(file_descriptor, file_path);
}

Result<std::string> read_text_fd(int file_descriptor, const std::filesystem::path &file_path) {
  const auto path = file_path.string();
  struct stat file_info{};
  // fstat 将文件状态写入 file_info，成功返回 0；S_ISREG 检查是否为普通文件。
  // || 短路：fstat 失败时，不再检查尚不可用的 st_mode。
  if (::fstat(file_descriptor, &file_info) != 0)
    return io_failure<std::string>(path, errno);
  if (!S_ISREG(file_info.st_mode))
    return failure<std::string>("invalid_attribute", "文本路径必须为普通文件：" + path);
  std::string text; // 逐块累积的原始文件内容，例 "2500\n"；返回前去首尾空白；也可能是多行 JSON，不手工固定内容。
  // 文本按 4096 字节分块读取，与原始采样点数量无关。
  std::array<char, 4096> read_buffer{};
  for (;;) {
    const auto bytes_read = ::read(file_descriptor, read_buffer.data(), read_buffer.size());
    if (bytes_read < 0) {
      const int system_errno = errno;
      if (system_errno == EINTR) continue; // 只重试被中断的读取，不重发触发/写命令。
      return io_failure<std::string>(path, system_errno);
    }
    if (bytes_read == 0) break; // EOF：文本已读完；正数才表示本次取得的字节数。
    // bytes_read 已确认为正，再转为 size_t；追加前限制总文本不超过 64 KiB。
    if (text.size() + static_cast<std::size_t>(bytes_read) > 65536)
      return failure<std::string>("attribute_too_large", "文本超过 64 KiB 上限");
    text.append(read_buffer.data(), static_cast<std::size_t>(bytes_read)); // 按实际字节数追加。
  }
  // 拒绝内容中的 NUL 字节；它不是文本字符 '0'。
  if (text.find('\0') != std::string::npos)
    return failure<std::string>("invalid_attribute", "文本包含 NUL");
  text = trim(std::move(text)); // 去首尾空白；全空白文本也视为无效。
  if (text.empty()) return failure<std::string>("empty_attribute", "文本为空：" + path);
  return {std::move(text), std::nullopt}; // 成功：文本交给 Result，error 无值。
}

// 严格解析完整的十进制整数；不接受溢出或 "2500abc" 这样的尾随内容。
// 将字符串数字转换为数字
// number_text 如 "2500" 或 "-120"；输入不含单位，必须整串解析成功，"2500abc" 失败。
Result<std::int64_t> parse_integer(const std::string &number_text) {
  std::int64_t integer_value = 0;
  // 解析整段文本；数字写入 integer_value，parse_status 保存状态和停止位置。
  const auto parse_status = std::from_chars(number_text.data(), number_text.data() + number_text.size(), integer_value);
  // ec == std::errc{} 表示无转换错误；ptr == 末尾表示整个文本都被解析。
  if (number_text.empty() || parse_status.ec != std::errc{} ||
      parse_status.ptr != number_text.data() + number_text.size())
    return failure<std::int64_t>("invalid_integer", "不是有效的十进制整数");
  return {integer_value, std::nullopt};
}

// 与整数解析统一使用 from_chars；拒绝尾随内容、越界和非有限数值。
// 把整段文本解析成一个有限的 double 数值，当前主要用于解析 scale 和 offset
// number_text 如 "0.001" 或 "1.25e-3"；输入不含单位，结果必须有限且无越界。
Result<double> parse_decimal(const std::string &number_text) {
  double decimal_value = 0;
  // 默认支持普通小数和科学计数法；不依赖 locale，不跳过空白，不接受开头正号。
  const auto parse_status = std::from_chars(
      number_text.data(), number_text.data() + number_text.size(), decimal_value);
  // 错误码、停止位置和有限性必须全部通过；越界包括溢出及下溢为零。
  if (number_text.empty() || parse_status.ec != std::errc{} ||
      parse_status.ptr != number_text.data() + number_text.size() || !std::isfinite(decimal_value))
    return failure<double>("invalid_decimal", "不是有限的十进制数");
  return {decimal_value, std::nullopt};
}

// 系统时间转 UTC 文本，当前输出到秒；不用于计算超时。
// 返回 UTC 秒级文本，如 "2026-11-16T03:20:10Z"；末尾 Z 固定，不输出 +08:00 本地时间。
std::string format_utc_time(std::chrono::system_clock::time_point system_time) {
  const auto unix_seconds = std::chrono::system_clock::to_time_t(system_time);
  std::tm utc_parts{};
  gmtime_r(&unix_seconds, &utc_parts); // 把结果写入调用者提供的 tm，供各线程独立使用。
  std::ostringstream formatted_time;
  formatted_time << std::put_time(&utc_parts, "%Y-%m-%dT%H:%M:%SZ"); // 末尾 Z 表示 UTC。
  return formatted_time.str();
}

// 取得当前系统时间，仅用于可读 UTC 标记，不用于计算超时。
// 返回本机当前系统时钟的 UTC 文本，例如 "2026-11-16T03:20:10Z"，不是超时计时值。
std::string utc_now() { return format_utc_time(std::chrono::system_clock::now()); }

} // namespace edgesense
