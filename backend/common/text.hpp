#pragma once

#include "common/result.hpp"
#include <cstdint>
#include <filesystem>

namespace edgesense {
// 成功返回去首尾空白的非空文本，例文件内容 "2500\n" 得到 "2500"；也可读完整 JSON 配置；失败返回 Error。
Result<std::string> read_text_file(const std::filesystem::path &path);
// text 填完整十进制整数，例 "2500"、"-120"；不带单位、首尾空白或尾随文本，"2500abc" 会失败。
Result<std::int64_t> parse_integer(const std::string &text);
// text 填有限十进制数，例 "0.001"、"1.25e-3"；不接受单位、逗号小数、前导 +、NaN 或无穷大。
Result<double> parse_decimal(const std::string &text);
} // namespace edgesense
