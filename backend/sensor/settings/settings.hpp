#pragma once

#include "domain/observation.hpp"
#include "sensor/iio/device_io.hpp"

#include <array>
#include <atomic>
#include <map>
#include <optional>
#include <string>

namespace edgesense {

std::optional<Error> configuration_key_error(const std::string &key);

// settings 键为完整属性键、值为待写字符串，例 {{"feature/sensor_acquisition_mode", "alternating"}, {"feature/sensor_raw_batch_samples", "4096"}}。
Result<ValidatedOperation> validate_configuration_settings(const std::map<std::string, std::string> &settings);

std::optional<Error> configuration_precondition(const DeviceObservation &device,
    const SensorConfig &sensor, const ValidatedOperation &plan,
    std::array<bool, waveform_roles.size()> stream_owned = {});

// expected_identity 填上轮观测得到的 sysfs_identity 多行指纹；为空串则跳过进入前预校验。
ConfigurationOutcome apply_configuration(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, const ValidatedOperation &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity = {}, const CaptureDeadlineObserver &on_deadline = {},
    std::optional<std::chrono::milliseconds> timeout_override = {});

} // namespace edgesense
