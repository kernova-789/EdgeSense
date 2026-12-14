#pragma once

#include "domain/observation.hpp"
#include "sensor/catalog/catalog.hpp"
#include "sensor/iio/device_io.hpp"
#include "sensor/iio/iio.hpp"

#include <atomic>

namespace edgesense {

FeatureObservation observe_features(AttributeReader &reader,
    const std::vector<FeatureChannelSpec> &channels, bool online, int stale_after_ms,
    const Result<AcquisitionSnapshot> &initial_state);

Result<Quantity> convert_feature_value(double raw_value, double scale_factor, double offset_value,
    Unit iio_unit, Unit output_unit);

std::optional<Error> feature_capture_precondition(const DeviceObservation &device);

// expected_identity 填上轮观测得到的 sysfs_identity 多行指纹；为空串则跳过进入前预校验。
FeatureCaptureOutcome capture_feature(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, int stale_after_ms, const DeviceOperation &task,
    const std::atomic<bool> &stopping, const std::string &expected_identity = {},
    const CaptureDeadlineObserver &on_deadline = {},
    std::optional<std::chrono::milliseconds> timeout_override = {});

} // namespace edgesense
