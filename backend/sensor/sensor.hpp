#pragma once

#include "domain/types.hpp"

namespace edgesense {

// 读取文本并去首尾空白；失败保留系统错误，最多接受 64 KiB。
Result<std::string> read_attribute(const std::filesystem::path &attribute_path);
// 严格解析完整数值文本，拒绝尾随字符、溢出及非有限浮点数。
Result<std::int64_t> parse_integer(const std::string &number_text);
Result<double> parse_decimal(const std::string &number_text);
// 发现并按实际父路径配对，再按配置选择唯一物理实例。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root);
Result<DeviceMapping> select_device(const std::vector<DeviceMapping> &discovered_devices,
                                    const SensorConfig &sensor_config);
// 执行一轮只读观察；保留局部失败，不保证逐项特征来自同轮采样。
Observation observe_sensor(const std::filesystem::path &iio_root,
                           const SensorConfig &sensor_config, int stale_after_ms);

} // namespace edgesense
