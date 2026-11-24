#include "sensor/detail.hpp"
#include "sensor/iio.hpp"

#include <cmath>

namespace edgesense {

// 调用者提供真实 scale/offset 和通道单位，本函数只负责检查与计算。
Result<Quantity> convert_feature_value(double raw_value, double scale_factor, double offset_value,
                             Unit iio_unit, Unit output_unit) {
  // 无捕获 lambda 统一组装失败结果，错误中没有系统调用 errno。
  // message 填可读失败原因，如 "原始值、scale 或 offset 无效"；机器码固定为 invalid_quantity。
  const auto invalid_quantity = [](const std::string &message) -> Result<Quantity> {
    return {std::nullopt, Error{"invalid_quantity", message}};
  };
  // 拒绝 NaN/无穷大；scale > 0 是当前支持通道的约束。
  if (!std::isfinite(raw_value) || !std::isfinite(scale_factor) || scale_factor <= 0 ||
      !std::isfinite(offset_value))
    return invalid_quantity("原始值、scale 或 offset 无效");
  // 暂缓元数据未确认的转换；并非 IIO 自定义通道天然没有单位。
  if (iio_unit == Unit::device_defined || output_unit == Unit::device_defined)
    return invalid_quantity("自定义通道的物理单位尚未确认，不能推断为 Pa 或 dB");
  const double iio_value = (raw_value + offset_value) * scale_factor; // 先加偏移，再缩放为 IIO 单位。
  double output_value; // 相同单位直接保留；否则匹配下方支持的转换方向。
  if (iio_unit == Unit::milli_celsius && output_unit == Unit::celsius)
    output_value = iio_value / 1000.0;
  else if (iio_unit == Unit::acceleration && output_unit == Unit::gravity)
    output_value = iio_value / 9.80665; // m/s² 转为标准重力加速度倍数 g。
  else if (iio_unit == Unit::velocity && output_unit == Unit::millimetres_per_second)
    output_value = iio_value * 1000.0;
  else if (iio_unit == Unit::distance && output_unit == Unit::micrometres)
    output_value = iio_value * 1000000.0;
  else if (iio_unit == output_unit)
    output_value = iio_value;
  else
  // 未实现的方向也拒绝，例如 °C → 毫摄氏度，不能只更换单位标签。
    return invalid_quantity("不兼容的物理量单位转换");
  // 有限输入在乘法或单位转换后仍可能溢出，因此再次检查结果。
  if (!std::isfinite(iio_value) || !std::isfinite(output_value))
    return invalid_quantity("物理量换算溢出");
  // 同时保存 IIO 值与业务值，Result 的 error 无值表示成功。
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
    // path 是 feature 目录内的相对属性名，如 "in_temp_raw"；不是 "feature/in_temp_raw"，role 在此固定。
    const auto read_feature_attribute = [&](const std::string &path) { return reader.read(DeviceRole::feature, path); };
    const auto age = read_feature_attribute("sensor_sample_age_ms");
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
    if (result.sample_age_ms)
      result.estimated_sample_at = format_utc_time(wall_time - std::chrono::milliseconds(*result.sample_age_ms));
    const bool inputs_fresh = online && initial_state.data->state.feature_valid && !age_error && result.sample_age_ms &&
        *result.sample_age_ms < static_cast<std::uint64_t>(stale_after_ms);
    for (const auto &channel_spec : channels) {
      Measurement measurement;
      const auto attribute_base = "in_" + channel_spec.channel_name; // 如 temp → in_temp，再拼 _raw/_scale/_offset。
      const auto raw_attribute = read_feature_attribute(attribute_base + "_raw");
      if (!raw_attribute) measurement.error = raw_attribute.error;
      else {
        const auto parsed_raw = parse_integer(*raw_attribute.data);
        measurement.raw = parsed_raw.data;
        measurement.error = parsed_raw.error;
        if (parsed_raw) {
          // 当前驱动特征编码：温度 s16、标志 u8、其余 u16，不是物理量范围。
          const auto minimum_raw = channel_spec.channel_name == "temp" ? -32768 : 0;
          const auto maximum_raw = channel_spec.channel_name == "temp" ? 32767 :
              channel_spec.channel_name == "count6_startup_flags" ? 255 : 65535;
          if (*parsed_raw.data < minimum_raw || *parsed_raw.data > maximum_raw)
            measurement.error = Error{"invalid_raw_range", "原始特征超出该通道的扫描位宽范围"};
        }
      }
      if (channel_spec.has_scale) {
        const auto scale_attribute = read_feature_attribute(attribute_base + "_scale");
        if (!scale_attribute) measurement.error = scale_attribute.error;
        else {
          const auto parsed_scale = parse_decimal(*scale_attribute.data);
          measurement.scale = parsed_scale.data;
          if (!parsed_scale) measurement.error = parsed_scale.error;
        }
      } else measurement.scale = 1.0; // 位字段无 scale，按比例 1 保留数值。
      // 只有可选 offset 属性不存在时按 0；权限或其他读取错误仍阻止换算。
      const auto offset_attribute = read_feature_attribute(attribute_base + "_offset");
      if (offset_attribute) {
        const auto parsed_offset = parse_decimal(*offset_attribute.data);
        measurement.offset = parsed_offset.data;
        if (!parsed_offset) measurement.error = parsed_offset.error;
      } else if (offset_attribute.error->system_errno == ENOENT) measurement.offset = 0.0;
      else measurement.error = offset_attribute.error;
      if (!inputs_fresh) measurement.error = Error{"input_unavailable", "设备离线、无有效样本年龄或输入已过期"};
      // 这是当前后端的暂缓策略，不表示驱动没有提供自定义单位定义。
      if (channel_spec.iio_unit == Unit::device_defined)
        measurement.error = Error{"unit_unconfirmed", "该自定义通道的物理单位/比例尚未确认；保留 raw/scale，物理值待确认"};
      // optional 只检查有无内容；有效的 raw=0、offset=0 都能进入换算。
      if (!measurement.error && measurement.raw && measurement.scale && measurement.offset) {
        const auto conversion_result = convert_feature_value(static_cast<double>(*measurement.raw), *measurement.scale,
                                                    *measurement.offset, channel_spec.iio_unit,
                                                    channel_spec.output_unit);
        measurement.quantity = conversion_result.data;
        measurement.error = conversion_result.error;
      }
      result.measurements[channel_spec.channel_name] = std::move(measurement); // 将本通道结果交给本轮观察。
    }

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

} // namespace edgesense
