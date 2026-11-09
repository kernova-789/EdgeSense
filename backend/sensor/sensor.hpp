#pragma once

#include "domain/observation.hpp"
#include "sensor/iio/attribute_reader.hpp"

namespace edgesense {

// 发现已知 IIO 角色，并按实际物理父路径配对。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root);
// 从发现结果中按父路径和型号选择唯一实例，拒绝歧义或角色错误。
Result<DeviceMapping> select_device(const std::vector<DeviceMapping> &discovered_devices,
                                    const SensorConfig &sensor_config);
// 执行一轮只读观察；保留局部失败，不保证逐项特征来自同轮采样。
// 可选缓存用于跨轮保存静态/慢速读回；cache_now 仅控制刷新期限，便于夹具验证。
DeviceObservation observe_sensor(const std::filesystem::path &iio_root,
                           const SensorConfig &sensor_config, int stale_after_ms,
                           AttributeCache *attribute_cache = nullptr,
                           std::chrono::steady_clock::time_point cache_now = std::chrono::steady_clock::now(),
                           std::optional<DeviceRole> route = std::nullopt);

} // namespace edgesense
