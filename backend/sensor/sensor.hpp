#pragma once

#include "domain/observation.hpp"
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>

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

// 单轮观察入口（当 cache 为空时不保留跨轮会话缓存）。
DeviceObservation observe_sensor(const std::filesystem::path &iio_root, const SensorConfig &config,
    int stale_after_ms, AttributeCache *cache = nullptr);

struct ValidatedOperation {
  OperationKind kind = OperationKind::batch_capture;
  DeviceRole route = DeviceRole::feature;
  std::map<std::string, std::string> settings; // 配置类操作的键值表：键为完整属性键（例 "feature/sensor_baudrate"），值为待写文本（例 "115200"）；采集类操作为空。
  bool uses_serial = false;
  std::array<bool, 2> pauses_waveform_stream{false, false}; // 依次对应 raw、sound。
  std::array<bool, 3> touched_roles{true, false, false};    // 依次对应 feature、raw、sound。
};

enum class OperationTargetKind {
  feature_capture,
  raw_capture,
  sound_capture,
  configuration,
  firmware_update,
  unsupported
};

OperationTargetKind classify_operation_target(const OperationRequest &request);
Result<ValidatedOperation> validate_operation_request(const OperationRequest &request);
Result<DeviceRole> validate_waveform_request(const OperationRequest &request);

// expected_identity 填上轮观测得到的 sysfs_identity 多行指纹（含父路径、型号及各角色目录 dev:ino）。
bool device_identity_matches(const DeviceMapping &mapping, const std::string &expected_identity);
Result<AttributeObservations> read_control_attributes(const DeviceMapping &mapping,
    const std::string &expected_identity, const std::function<bool()> &should_abort = {});

bool device_selects_automatic_waveform(const DeviceObservation &device, DeviceRole role);
bool device_retaining_waveform_stream(const DeviceObservation &device, DeviceRole role);

std::optional<Error> feature_readiness_error(const DeviceObservation &device, const CollectionConfig &config);
std::optional<Error> waveform_readiness_error(const DeviceObservation &device, DeviceRole role,
    const SensorConfig &sensor, const CollectionConfig &config, bool in_progress, bool stream_owned = false);
std::optional<Error> configuration_readiness_error(const DeviceObservation &device,
    const SensorConfig &sensor, const CollectionConfig &config,
    const std::optional<ValidatedOperation> &plan = std::nullopt,
    std::array<bool, 2> stream_owned = {false, false});

// 以下各执行入口的 expected_identity 均填上轮观测得到的 sysfs_identity 多行指纹，用于进入会话前防重连串台。
FeatureCaptureOutcome capture_feature(const DeviceMapping &mapping, const SensorConfig &sensor,
    int stale_after_ms, const DeviceOperation &task, const std::atomic<bool> &stopping,
    const std::string &expected_identity, const CaptureDeadlineObserver &on_deadline = {});

WaveformCaptureOutcome capture_waveform(const DeviceMapping &mapping, const DeviceOperation &task,
    const std::atomic<bool> &stopping, const std::string &expected_identity,
    const CaptureDeadlineObserver &on_deadline = {});

struct ConfigurationResult {
  OperationReport report;
  bool modified_serial_settings = false;
};

ConfigurationResult execute_configuration(const DeviceMapping &mapping, const SensorConfig &sensor,
    const ValidatedOperation &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity, const CaptureDeadlineObserver &on_deadline = {});

// 面向 Collector 的连续波形收流控制器门面，隐藏底层 IIO 会话细节。
class WaveformStreamController {
public:
  WaveformStreamController();
  ~WaveformStreamController();
  WaveformStreamController(const WaveformStreamController &) = delete;
  WaveformStreamController &operator=(const WaveformStreamController &) = delete;

  // revision 例 "cfg-9ab7d2"；device_generation 例 "device-9a3f01c8-0-1"；
  // batch_prefix 为自动批次 ID 前缀（例 "auto-raw-9a3f01c8-0"）；expected_identity 为 sysfs_identity 多行指纹。
  OperationReport run(const DeviceMapping &mapping, DeviceRole role,
      const std::string &revision, const std::string &device_generation, const std::string &batch_prefix,
      const std::string &expected_identity, const std::atomic<bool> &stopping,
      const std::function<bool()> &keep_running,
      const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_automatic_batch,
      const std::function<void(bool, const std::optional<Error> &)> &on_state_change = {});

  bool is_streaming() const;
  std::optional<Error> wait_until_streaming(std::chrono::steady_clock::time_point deadline,
      const std::atomic<bool> &stopping);

  WaveformCaptureOutcome capture_manual(const DeviceOperation &task,
      const std::atomic<bool> &stopping, const CaptureDeadlineObserver &on_deadline = {});

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// 发现已知 IIO 角色，并按实际物理父路径配对。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root);
// 从发现结果中按父路径和型号选择唯一实例，拒绝歧义或角色错误。
Result<DeviceMapping> select_device(const std::vector<DeviceMapping> &discovered_devices,
                                    const SensorConfig &sensor_config);
} // namespace edgesense
