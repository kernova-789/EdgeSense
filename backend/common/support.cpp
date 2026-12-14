#include "common/support.hpp"

#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <locale.h>
#include <mutex>
#include <random>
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
Result<std::string> read_text_file(const std::filesystem::path &file_path, TextTermination termination) {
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
  return read_text_fd(file_descriptor, file_path, termination);
}

Result<std::string> read_text_fd(int file_descriptor, const std::filesystem::path &file_path,
    TextTermination termination) {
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
  // 部分旧内核 sysfs 会把换行后的 NUL 计入返回长度。
  if (termination == TextTermination::newline_then_nul &&
      text.size() >= 2 && text.back() == '\0' && text[text.size() - 2] == '\n')
    text.pop_back();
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

// 把整段文本解析成一个有限的 double 数值，当前主要用于解析 scale 和 offset
// number_text 如 "0.001" 或 "1.25e-3"；输入不含单位，结果必须有限且无越界。
Result<double> parse_decimal(const std::string &number_text) {
  // Debian 11 的 GCC 10 没有浮点 from_chars。固定 C locale，保留原十进制语法。
  static const struct NumericLocale {
    locale_t handle = newlocale(LC_NUMERIC_MASK, "C", nullptr);
    ~NumericLocale() { if (handle) freelocale(handle); }
  } locale;
  if (!locale.handle || number_text.empty() || number_text.front() == '+' ||
      number_text.find_first_not_of("0123456789eE+.-") != std::string::npos)
    return failure<double>("invalid_decimal", "不是有限的十进制数");

  char *end = nullptr;
  errno = 0;
  const double decimal_value = strtod_l(number_text.c_str(), &end, locale.handle);
  if (end != number_text.c_str() + number_text.size() || !std::isfinite(decimal_value) ||
      (errno == ERANGE && decimal_value == 0.0))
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

std::int64_t to_utc_microseconds(std::chrono::system_clock::time_point time) {
  return std::chrono::duration_cast<std::chrono::microseconds>(time.time_since_epoch()).count();
}

std::int64_t utc_now_us() {
  return to_utc_microseconds(std::chrono::system_clock::now());
}

// iso_utc 须为 20 字符 UTC 秒级文本，例 "2026-11-16T03:20:10Z"；不接受毫秒或非 Z 时区后缀。
std::optional<std::int64_t> parse_utc_microseconds(const std::string &iso_utc) {
  if (iso_utc.size() != 20 || iso_utc[4] != '-' || iso_utc[7] != '-' ||
      iso_utc[10] != 'T' || iso_utc[13] != ':' || iso_utc[16] != ':' || iso_utc[19] != 'Z')
    return std::nullopt;
  const auto part = [&](std::size_t pos, std::size_t len, int &out) {
    const auto res = std::from_chars(iso_utc.data() + pos, iso_utc.data() + pos + len, out);
    return res.ec == std::errc{} && res.ptr == iso_utc.data() + pos + len;
  };
  int year = 0, month = 0, mday = 0, hour = 0, minute = 0, sec = 0;
  if (!part(0, 4, year) || !part(5, 2, month) || !part(8, 2, mday) ||
      !part(11, 2, hour) || !part(14, 2, minute) || !part(17, 2, sec))
    return std::nullopt;
  if (year < 1970 || year > 9999 || month < 1 || month > 12 || mday < 1 || mday > 31 ||
      hour < 0 || hour > 23 || minute < 0 || minute > 59 || sec < 0 || sec > 60)
    return std::nullopt;
  std::tm utc_tm{};
  utc_tm.tm_year = year - 1900;
  utc_tm.tm_mon = month - 1;
  utc_tm.tm_mday = mday;
  utc_tm.tm_hour = hour;
  utc_tm.tm_min = minute;
  utc_tm.tm_sec = sec;
  const time_t epoch_sec = ::timegm(&utc_tm);
  if (epoch_sec < 0 || utc_tm.tm_year != year - 1900 ||
      utc_tm.tm_mon != month - 1 || utc_tm.tm_mday != mday)
    return std::nullopt;
  return static_cast<std::int64_t>(epoch_sec) * 1000000LL;
}

// 返回 16 位小写十六进制运行 ID，例 "9a3f01c8b4e27d10"。
std::string generate_run_id() {
  std::random_device rd;
  const std::uint64_t high = static_cast<std::uint64_t>(rd());
  const std::uint64_t low = static_cast<std::uint64_t>(rd());
  const std::uint64_t combined = (high << 32) ^ low ^ static_cast<std::uint64_t>(utc_now_us());
  std::ostringstream out;
  out << std::hex << std::setw(16) << std::setfill('0') << combined;
  return out.str();
}

namespace {
LogLevel configured_log_level() noexcept {
  static const LogLevel min_level = []() noexcept {
    const char *env = std::getenv("EDGESENSE_LOG_LEVEL");
    if (!env) return LogLevel::warn;
    const std::string_view val(env);
    if (val == "info" || val == "INFO" || val == "debug" || val == "DEBUG") return LogLevel::info;
    if (val == "error" || val == "ERROR") return LogLevel::error;
    if (val == "off" || val == "OFF" || val == "none" || val == "NONE") return LogLevel::off;
    return LogLevel::warn;
  }();
  return min_level;
}

const char *log_level_tag(LogLevel level) noexcept {
  switch (level) {
  case LogLevel::info: return "INFO";
  case LogLevel::warn: return "WARN";
  case LogLevel::error: return "ERROR";
  case LogLevel::off: break;
  }
  return "WARN";
}
} // namespace

void log_event(LogLevel level, std::string_view component, std::string_view message) noexcept {
  if (level == LogLevel::off || static_cast<int>(level) < static_cast<int>(configured_log_level()))
    return;
  try {
    static std::mutex log_mutex;
    const auto ts = utc_now();
    std::lock_guard<std::mutex> lock(log_mutex);
    std::cerr << '[' << ts << "] [" << log_level_tag(level) << "] [" << component << "] "
              << message << '\n';
  } catch (...) {
  }
}

} // namespace edgesense
