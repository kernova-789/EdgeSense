#pragma once

#include "domain/observation.hpp"
#include "sensor/iio/device_io.hpp"

#include <array>
#include <atomic>
#include <map>
#include <optional>
#include <string>

namespace edgesense {

struct ConfigurationPlan {
  DeviceRole primary_role = DeviceRole::feature;
  std::map<std::string, std::string> settings; // 键为完整属性键，例 "feature/sensor_baudrate"、"raw/current_timestamp_clock"；值为待写文本，例 "115200"、"monotonic"。
  bool uses_serial = false;
  std::array<bool, 2> pauses_waveform_stream{false, false}; // 依次对应 raw、sound。
  std::array<bool, 3> touched_roles{true, false, false};    // 依次对应 feature、raw、sound。
};

struct ConfigurationOutcome {
  OperationReport report;
  bool modified_serial_settings = false;
};

// 配置属性键的分类结果，用于路由配置下发并区分“未开放的 OTA”与“未知/不可配置键”。
enum class SettingKeyClassification {
  configurable,    // 白名单内允许通过配置流程修改的驱动/硬件参数（19 项，如 "feature/sensor_baudrate"、"raw/current_timestamp_clock"）。
  firmware_update, // 专指 OTA 固件升级入口 "feature/sensor_firmware_update"；当前后端尚未开放，单独归类以返回明确拒绝码。
  unknown          // 非可配置项（如只读属性、单次采集触发命令或拼错/不存在的未知属性键）。
};

// key 填完整属性键，例 "feature/sensor_acquisition_mode"、"raw/current_timestamp_clock" 或 "feature/sensor_firmware_update"。
SettingKeyClassification classify_setting_key(const std::string &key, DeviceRole *out_role = nullptr);

// settings 键为完整属性键、值为待写字符串，例 {{"feature/sensor_acquisition_mode", "alternating"}, {"feature/sensor_raw_batch_samples", "4096"}}。
Result<ConfigurationPlan> validate_configuration_settings(const std::map<std::string, std::string> &settings);

std::optional<Error> configuration_precondition(const DeviceObservation &device,
    const SensorConfig &sensor, const ConfigurationPlan &plan,
    std::array<bool, 2> stream_owned = {false, false});

// expected_identity 填上轮观测得到的 sysfs_identity 多行指纹；为空串则跳过进入前预校验。
ConfigurationOutcome apply_configuration(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, const ConfigurationPlan &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity = {}, const CaptureDeadlineObserver &on_deadline = {},
    std::optional<std::chrono::milliseconds> timeout_override = {});

} // namespace edgesense
