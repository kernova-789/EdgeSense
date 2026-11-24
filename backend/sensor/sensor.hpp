#pragma once

#include "domain/observation.hpp"
#include <atomic>

namespace edgesense {
class AttributeCache;

// 每台设备持有一份跨轮缓存。观察和缓存失效由调用方串行执行。
class SensorObserver {
public:
  SensorObserver();
  ~SensorObserver();
  DeviceObservation observe(const std::filesystem::path &iio_root, const SensorConfig &config, int stale_after_ms);
private:
  std::unique_ptr<AttributeCache> cache_;
};

bool device_identity_matches(const DeviceMapping &mapping, const std::string &expected_identity);
Result<AttributeObservations> read_control_attributes(const DeviceMapping &mapping, const std::string &expected_identity);
Result<DeviceRole> validate_waveform_request(const OperationRequest &request);
std::optional<Error> waveform_readiness_error(const DeviceObservation &device, DeviceRole role,
    const SensorConfig &sensor, const CollectionConfig &config, bool in_progress);
WaveformCaptureOutcome capture_waveform(const DeviceMapping &mapping, const DeviceOperation &task,
    const std::atomic<bool> &stopping, const std::string &expected_identity,
    const CaptureDeadlineObserver &on_deadline = {});

// 发现已知 IIO 角色，并按实际物理父路径配对。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root);
// 从发现结果中按父路径和型号选择唯一实例，拒绝歧义或角色错误。
Result<DeviceMapping> select_device(const std::vector<DeviceMapping> &discovered_devices,
                                    const SensorConfig &sensor_config);
} // namespace edgesense
