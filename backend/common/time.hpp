#pragma once

#include <chrono>
#include <string>

namespace edgesense {

// 将指定系统时间格式化为 UTC 字符串。
// 返回 UTC、精确到秒，例 "2026-11-16T03:20:10Z"；Z 表示 UTC，不是北京时间或数值时间戳。
std::string format_utc_time(std::chrono::system_clock::time_point time);
// 取得当前系统时间并格式化为 UTC 字符串。
// 返回当前 UTC 文本，例 "2026-11-16T03:20:10Z"；无需调用方填写，也不用于计算超时。
std::string utc_now();

} // namespace edgesense
