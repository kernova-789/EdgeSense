#pragma once

#include "domain/types.hpp"
#include "sensor/attribute_reader.hpp"

namespace edgesense {

// 读取文本并去首尾空白；失败保留系统错误，最多接受 64 KiB。
Result<std::string> read_attribute(const std::filesystem::path &attribute_path);
// 严格解析完整数值文本，拒绝尾随字符、溢出及非有限浮点数。
// 两者均使用 from_chars，不接受开头正号或首尾空白；浮点下溢为零也视为失败。
Result<std::int64_t> parse_integer(const std::string &number_text);
// 将完整文本解析为有限 double，主要用于 scale/offset。
Result<double> parse_decimal(const std::string &number_text);
// 发现已知 IIO 角色，并按实际物理父路径配对。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root);
// 从发现结果中按父路径和型号选择唯一实例，拒绝歧义或角色错误。
Result<DeviceMapping> select_device(const std::vector<DeviceMapping> &discovered_devices,
                                    const SensorConfig &sensor_config);
// 执行一轮只读观察；保留局部失败，不保证逐项特征来自同轮采样。
// 可选缓存用于跨轮保存静态/慢速读回；cache_now 仅控制刷新期限，便于夹具验证。
Observation observe_sensor(const std::filesystem::path &iio_root,
                           const SensorConfig &sensor_config, int stale_after_ms,
                           AttributeCache *attribute_cache = nullptr,
                           std::chrono::steady_clock::time_point cache_now = std::chrono::steady_clock::now());

} // namespace edgesense
