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
  std::map<std::string, std::string> settings;
  bool uses_serial = false;
  std::array<bool, 2> pauses_waveform_stream{false, false}; // 依次对应 raw、sound。
  std::array<bool, 3> touched_roles{true, false, false};    // 依次对应 feature、raw、sound。
};

struct ConfigurationOutcome {
  OperationReport report;
  bool modified_serial_settings = false;
};

enum class SettingKeyClassification {
  configurable,
  firmware_update,
  unknown
};

SettingKeyClassification classify_setting_key(const std::string &key, DeviceRole *out_role = nullptr);

Result<ConfigurationPlan> validate_configuration_settings(const std::map<std::string, std::string> &settings);

std::optional<Error> configuration_precondition(const DeviceObservation &device,
    const SensorConfig &sensor, const ConfigurationPlan &plan,
    std::array<bool, 2> stream_owned = {false, false});

ConfigurationOutcome apply_configuration(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, const ConfigurationPlan &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity = {}, const CaptureDeadlineObserver &on_deadline = {},
    std::optional<std::chrono::milliseconds> timeout_override = {});

} // namespace edgesense
