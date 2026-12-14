#include "sensor/feature/feature.hpp"

#include <cmath>

namespace edgesense {

namespace {

std::optional<Error> feature_schedule_error(const AcquisitionState &state) {
  if (state.idle_reason == "firmware_blocked" || state.idle_reason == "control_busy")
    return Error{"device_busy", "驱动正在执行固件或独占控制事务"};
  if (state.connection != "ready")
    return Error{"device_not_ready", "驱动尚未完成连接和配置"};
  return std::nullopt;
}

// 即使某一项读取失败，也保留该通道其他有效读数，供遥测诊断。
Measurement read_measurement(AttributeReader &reader, const FeatureChannelSpec &channel, bool inputs_fresh) {
  Measurement measurement;
  const auto base = "in_" + channel.channel_name;
  const auto raw = reader.read(DeviceRole::feature, base + "_raw");
  if (!raw) measurement.error = raw.error;
  else {
    const auto parsed = parse_integer(*raw.data);
    measurement.raw = parsed.data;
    measurement.error = parsed.error;
    const bool temperature = channel.channel_name == "temp";
    const auto minimum = temperature ? -32768 : 0;
    const auto maximum = temperature ? 32767 : channel.channel_name == "count6_startup_flags" ? 255 : 65535;
    if (parsed && (*parsed.data < minimum || *parsed.data > maximum))
      measurement.error = Error{"invalid_raw_range", "原始特征超出该通道的扫描位宽范围"};
  }

  const auto read_decimal = [&](const char *suffix, std::optional<double> missing = {}) -> std::optional<double> {
    const auto attr = reader.read(DeviceRole::feature, base + suffix);
    if (!attr) {
      if (missing && attr.error->system_errno == ENOENT) return missing;
      measurement.error = attr.error;
      return std::nullopt;
    }
    const auto parsed = parse_decimal(*attr.data);
    if (!parsed) measurement.error = parsed.error;
    return parsed.data;
  };
  measurement.scale = channel.has_scale ? read_decimal("_scale") : 1.0;
  measurement.offset = read_decimal("_offset", 0.0);
  if (!inputs_fresh) measurement.error = Error{"input_unavailable", "设备离线、无有效样本年龄或输入已过期"};
  if (channel.iio_unit == Unit::device_defined)
    measurement.error = Error{"unit_unconfirmed", "该自定义通道的物理单位/比例尚未确认；保留 raw/scale，物理值待确认"};
  if (!measurement.error && measurement.raw && measurement.scale && measurement.offset) {
    const auto converted = convert_feature_value(static_cast<double>(*measurement.raw), *measurement.scale,
                                                 *measurement.offset, channel.iio_unit, channel.output_unit);
    measurement.quantity = converted.data;
    measurement.error = converted.error;
  }
  return measurement;
}

} // namespace

// 调用者提供真实 scale/offset 和通道单位，本函数只负责检查与计算。
Result<Quantity> convert_feature_value(double raw_value, double scale_factor, double offset_value,
                             Unit iio_unit, Unit output_unit) {
  const auto invalid_quantity = [](const std::string &message) -> Result<Quantity> {
    return {std::nullopt, Error{"invalid_quantity", message}};
  };
  if (!std::isfinite(raw_value) || !std::isfinite(scale_factor) || scale_factor <= 0 ||
      !std::isfinite(offset_value))
    return invalid_quantity("原始值、scale 或 offset 无效");
  if (iio_unit == Unit::device_defined || output_unit == Unit::device_defined)
    return invalid_quantity("自定义通道的物理单位尚未确认，不能推断为 Pa 或 dB");
  const double iio_value = (raw_value + offset_value) * scale_factor;
  double output_value;
  if (iio_unit == Unit::milli_celsius && output_unit == Unit::celsius)
    output_value = iio_value / 1000.0;
  else if (iio_unit == Unit::acceleration && output_unit == Unit::gravity)
    output_value = iio_value / 9.80665;
  else if (iio_unit == Unit::velocity && output_unit == Unit::millimetres_per_second)
    output_value = iio_value * 1000.0;
  else if (iio_unit == Unit::distance && output_unit == Unit::micrometres)
    output_value = iio_value * 1000000.0;
  else if (iio_unit == output_unit)
    output_value = iio_value;
  else
    return invalid_quantity("不兼容的物理量单位转换");
  if (!std::isfinite(iio_value) || !std::isfinite(output_value))
    return invalid_quantity("物理量换算溢出");
  return {Quantity{iio_value, iio_unit, output_value, output_unit}, std::nullopt};
}

FeatureObservation observe_features(AttributeReader &reader, const std::vector<FeatureChannelSpec> &channels,
    bool online, int stale_after_ms, const Result<AcquisitionSnapshot> &initial_state) {
  FeatureObservation result;
  run_operation(result.report, DeviceRole::feature, OperationKind::observation,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (!initial_state) return initial_state.error;
    operation.before(*initial_state.data);
    operation.phase(OperationPhase::reading);
    const auto age = reader.read(DeviceRole::feature, "sensor_sample_age_ms");
    result.age_observed_at = std::chrono::steady_clock::now();
    const auto wall_time = std::chrono::system_clock::now();
    std::optional<Error> age_error;
    if (!age) age_error = age.error;
    else {
      const auto parsed = parse_integer(*age.data);
      if (!parsed || *parsed.data < 0 || *parsed.data > 86400000)
        age_error = Error{"invalid_sample_age", "特征样本年龄无效"};
      else result.sample_age_ms = static_cast<std::uint64_t>(*parsed.data);
    }
    if (result.sample_age_ms) {
      const auto sample_time = wall_time - std::chrono::milliseconds(*result.sample_age_ms);
      result.estimated_sample_at = format_utc_time(sample_time);
      result.estimated_sample_utc_us = to_utc_microseconds(sample_time);
    }
    const bool inputs_fresh = online && initial_state.data->state.feature_valid && !age_error && result.sample_age_ms &&
        *result.sample_age_ms < static_cast<std::uint64_t>(stale_after_ms);
    for (const auto &channel : channels)
      result.measurements[channel.channel_name] = read_measurement(reader, channel, inputs_fresh);

    operation.phase(OperationPhase::validating);
    const auto final_state = reader.acquisition_snapshot();
    if (!final_state) return final_state.error;
    operation.after(*final_state.data);
    if (final_state.data->state.config_version != initial_state.data->state.config_version)
      return Error{"capture_context_changed", "读取特征期间驱动配置发生变化"};
    if (!final_state.data->state.feature_valid)
      return Error{"input_unavailable", "驱动特征缓存当前无效"};
    if (age_error) return age_error;
    if (!inputs_fresh) return Error{"input_unavailable", "特征样本不可用或已过期"};
    return std::nullopt;
  });
  if (!result.report.succeeded())
    for (auto &entry : result.measurements) entry.second.quantity.reset();
  return result;
}

std::optional<Error> feature_capture_precondition(const DeviceObservation &device) {
  if (!device.online) return Error{"offline", "设备尚未上线"};
  if (auto error = device.acquisition_error()) return error;
  return feature_schedule_error(device.acquisition->state);
}

FeatureCaptureOutcome capture_feature(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, int stale_after_ms, const DeviceOperation &task,
    const std::atomic<bool> &stopping, const std::string &expected_identity,
    const CaptureDeadlineObserver &on_deadline,
    std::optional<std::chrono::milliseconds> timeout_override) {
  FeatureCaptureOutcome outcome;
  std::optional<FeatureObservation> captured;
  run_operation(outcome.report, DeviceRole::feature, OperationKind::feature_capture,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
    if (task.request.requested_value != "1")
      return Error{"invalid_request", "特征单次采集触发值必须为 1"};
    if (mapping.feature_path.empty()) return Error{"device_missing", "设备特征控制节点缺失"};
    const auto deadline = std::chrono::steady_clock::now() +
        timeout_override.value_or(std::chrono::seconds{120});
    if (on_deadline) on_deadline(deadline);

    IioOwnershipGuard guard(io);
    if (const auto error = io.acquire(mapping, expected_identity)) return error;
    const auto initial_identity = io.stream_identity(mapping);
    if (!initial_identity) return initial_identity.error;

    const auto online = io.read_text(mapping.feature_path / "sensor_online");
    if (!online) return online.error;
    if (*online.data != "1") return Error{"offline", "设备尚未上线"};
    const auto before = decode_acquisition_snapshot(io.read_text(mapping.feature_path / "sensor_acquisition_status"));
    if (!before) return before.error;
    operation.before(*before.data);
    if (const auto error = feature_schedule_error(before.data->state)) return error;
    if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
    if (std::chrono::steady_clock::now() >= deadline)
      return Error{"capture_timeout", "特征单次采集超时，尚未触发"};

    operation.phase(OperationPhase::reading);
    if (const auto error = io.write_text(mapping.feature_path / "sensor_feature_capture", "1"))
      return error;
    if (stopping.load()) return Error{"service_stopping", "服务停止，特征采集已中止"};
    if (std::chrono::steady_clock::now() > deadline)
      return Error{"capture_timeout", "特征单次采集超时"};

    operation.phase(OperationPhase::validating);
    const auto after_identity = io.stream_identity(mapping);
    if (!after_identity || *after_identity.data != *initial_identity.data)
      return Error{"device_changed", "单次特征采集期间设备身份发生变化"};

    AttributeObservations local_observations;
    AttributeReader reader(mapping, sensor.revision, attributes_for_model(sensor.model),
                           local_observations, nullptr, io);
    const auto refreshed_state = reader.acquisition_snapshot();
    if (!refreshed_state) return refreshed_state.error;
    operation.after(*refreshed_state.data);
    if (refreshed_state.data->state.config_version != before.data->state.config_version)
      return Error{"capture_context_changed", "单次特征采集期间驱动配置发生变化"};
    auto observed = observe_features(reader, feature_channels_for_model(sensor.model), true,
                                     stale_after_ms, refreshed_state);
    if (observed.report.after_state) operation.after(*observed.report.after_state);
    if (!observed.report.succeeded())
      return observed.report.error.value_or(Error{"feature_capture_failed", "驱动未发布有效的新特征快照"});
    captured = std::move(observed);
    return std::nullopt;
  });
  if (outcome.report.succeeded() && captured) {
    captured->report = outcome.report;
    outcome.feature = std::move(captured);
  }
  return outcome;
}

} // namespace edgesense
