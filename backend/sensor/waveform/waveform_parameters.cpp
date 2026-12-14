#include "sensor/waveform/waveform.hpp"
#include "sensor/catalog/catalog.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace edgesense {
namespace {
constexpr std::uint32_t sound_rate_millihz = 16000000;
constexpr std::size_t sound_samples = 4096;
constexpr std::size_t sound_packet_bytes = 267;
constexpr auto minimum_timeout = std::chrono::milliseconds{45000};

constexpr std::uint32_t minimum_raw_rate_millihz = 533340;
constexpr std::uint32_t maximum_raw_rate_millihz = 26667000;
constexpr std::int64_t minimum_baudrate = 2400;
constexpr std::size_t raw_packet_bytes = 392;

std::optional<Error> verify_sound_parameters(IioDeviceIo &io, const DeviceMapping &mapping) {
  for (const auto &[name, expected] : std::array{
      std::pair{"sampling_frequency", std::int64_t{sound_rate_millihz / 1000}},
      std::pair{"sound_batch_samples", std::int64_t{sound_samples}}}) {
    const auto text = io.read_text(mapping.sound_path / name);
    if (!text) return text.error;
    const auto value = parse_integer(*text.data);
    if (!value || *value.data != expected)
      return Error{"unsupported_sound_parameters", "驱动声音参数与当前支持的批次不符"};
  }
  return std::nullopt;
}

Result<std::uint32_t> read_raw_rate(IioDeviceIo &io, const DeviceMapping &mapping) {
  const auto text = io.read_text(mapping.feature_path / "sensor_sampling_frequency");
  if (!text) return failure<std::uint32_t>(*text.error);
  const auto value = parse_decimal(*text.data);
  if (!value || *value.data < minimum_raw_rate_millihz / 1000.0 ||
      *value.data > maximum_raw_rate_millihz / 1000.0)
    return failure<std::uint32_t>("invalid_raw_rate", "驱动振动采样率无效");
  return {static_cast<std::uint32_t>(std::llround(*value.data * 1000)), std::nullopt};
}

Result<std::size_t> read_max_supported_raw_count(IioDeviceIo &io, const DeviceMapping &mapping) {
  const auto available = io.read_text(mapping.feature_path / "sensor_raw_batch_samples_available");
  if (!available) return failure<std::size_t>(*available.error);
  std::istringstream options(*available.data);
  std::size_t maximum = 0;
  for (std::string token; options >> token;) {
    const auto option = parse_integer(token);
    if (!option || !raw_sample_count_valid(*option.data))
      return failure<std::size_t>("invalid_raw_available", "驱动振动点数列表无效");
    maximum = std::max(maximum, static_cast<std::size_t>(*option.data));
  }
  if (maximum == 0) return failure<std::size_t>("invalid_raw_available", "驱动振动点数列表为空");
  return {maximum, std::nullopt};
}

// value 填 "default"（沿用驱动当前 sensor_raw_batch_samples）或 1024～32768 的二次幂文本，例 "4096"。
Result<std::size_t> read_raw_count(IioDeviceIo &io, const DeviceMapping &mapping, std::string value) {
  if (value == "default") {
    const auto current = io.read_text(mapping.feature_path / "sensor_raw_batch_samples");
    if (!current) return failure<std::size_t>(*current.error);
    value = *current.data;
  }
  const auto count = parse_integer(value);
  if (!count || !raw_sample_count_valid(*count.data))
    return failure<std::size_t>("unsupported_raw_parameters", "驱动振动批次点数无效");

  const auto available = io.read_text(mapping.feature_path / "sensor_raw_batch_samples_available");
  if (!available) return failure<std::size_t>(*available.error);
  std::istringstream options(*available.data);
  bool supported = false;
  for (std::string token; options >> token;) {
    const auto option = parse_integer(token);
    if (!option || !raw_sample_count_valid(*option.data))
      return failure<std::size_t>("invalid_raw_available", "驱动振动点数列表无效");
    supported |= *option.data == *count.data;
  }
  if (!supported) return failure<std::size_t>("unsupported_raw_parameters", "设备不支持所请求的振动点数");
  return {static_cast<std::size_t>(*count.data), std::nullopt};
}

// 覆盖最慢 2400 baud 串口下的完整采样、数据包线速传输（8N1 每字节 10 位）及驱动启动/恢复余量。
std::chrono::milliseconds waveform_timeout(std::size_t count, std::uint32_t rate_millihz,
                                           std::size_t packet_bytes) {
  const auto samples_per_second = rate_millihz / 1000;
  const auto sample_ms = (count * 1000 + samples_per_second - 1) / samples_per_second;
  const auto wire_bits = count / waveform_samples_per_packet * packet_bytes * 10;
  const auto wire_ms = (wire_bits * 1000ULL + minimum_baudrate - 1) / minimum_baudrate;
  return std::max(minimum_timeout, std::chrono::milliseconds{2 * sample_ms + wire_ms + 25000});
}
} // namespace

Result<std::array<double, 3>> read_raw_acceleration_scales(IioDeviceIo &io, const DeviceMapping &mapping) {
  std::array<double, 3> scales{};
  const auto &fields = waveform_route(DeviceRole::raw).fields;
  for (std::size_t axis = 0; axis < scales.size(); ++axis) {
    const auto text = io.read_text(mapping.raw_path / (std::string(fields[axis].name) + "_scale"));
    if (!text) return failure<std::array<double, 3>>(*text.error);
    const auto scale = parse_decimal(*text.data);
    if (!scale || *scale.data <= 0)
      return failure<std::array<double, 3>>("invalid_raw_scale", "振动三轴比例必须为正数");
    scales[axis] = *scale.data;
  }
  return {scales, std::nullopt};
}

// 用于长期连续流
Result<std::size_t> read_waveform_stream_buffer_length(IioDeviceIo &io, const DeviceMapping &mapping, DeviceRole role) {
  if (role == DeviceRole::sound) {
    if (const auto error = verify_sound_parameters(io, mapping)) return failure<std::size_t>(*error);
    return {std::size_t{8192}, std::nullopt};
  }
  const auto max_samples = read_max_supported_raw_count(io, mapping);
  if (!max_samples) return max_samples;
  if (const auto scales = read_raw_acceleration_scales(io, mapping); !scales)
    return failure<std::size_t>(*scales.error);
  return {std::min<std::size_t>(65536, std::max<std::size_t>(4096, *max_samples.data * 2)), std::nullopt};
}

bool valid_waveform_sampling_rate_millihz(DeviceRole role, std::uint32_t rate_millihz) {
  if (role == DeviceRole::sound) return rate_millihz == sound_rate_millihz;
  return rate_millihz >= minimum_raw_rate_millihz && rate_millihz <= maximum_raw_rate_millihz;
}

// 独占单批手动采集
Result<WaveformParameters> read_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const std::string &value) {
  if (role == DeviceRole::sound) {
    if (value != "1") return failure<WaveformParameters>("invalid_request", "声音触发值必须为 1");
    if (const auto error = verify_sound_parameters(io, mapping)) return failure<WaveformParameters>(*error);
    const auto timeout = waveform_timeout(sound_samples, sound_rate_millihz, sound_packet_bytes);
    return {WaveformParameters{sound_samples, 8192, sound_rate_millihz, timeout, {}}, std::nullopt};
  }

  const auto count = read_raw_count(io, mapping, value);
  if (!count) return failure<WaveformParameters>(*count.error);
  const auto scales = read_raw_acceleration_scales(io, mapping);
  if (!scales) return failure<WaveformParameters>(*scales.error);
  const auto rate = read_raw_rate(io, mapping);
  if (!rate) return failure<WaveformParameters>(*rate.error);
  const auto timeout = waveform_timeout(*count.data, *rate.data, raw_packet_bytes);
  return {WaveformParameters{*count.data, *count.data, *rate.data, timeout, *scales.data}, std::nullopt};
}

std::optional<Error> verify_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const WaveformParameters &parameters, const WaveformStatus &completed) {
  if (role == DeviceRole::sound) {
    if (completed.sampling_rate_millihz != parameters.rate_millihz)
      return Error{"invalid_sound_quality", "驱动完成状态的声音采样率与本次任务不符"};
    return verify_sound_parameters(io, mapping);
  }
  if (completed.sampling_rate_millihz < minimum_raw_rate_millihz ||
      completed.sampling_rate_millihz > maximum_raw_rate_millihz)
    return Error{"invalid_raw_quality", "驱动完成状态未确认有效振动采样率"};
  if (completed.sampling_rate_millihz != parameters.rate_millihz)
    return Error{"capture_context_changed", "驱动以不同于准备阶段的采样率完成振动采集"};
  const auto rate = read_raw_rate(io, mapping);
  if (!rate) return rate.error;
  const auto scales = read_raw_acceleration_scales(io, mapping);
  if (!scales) return scales.error;
  if (*rate.data != completed.sampling_rate_millihz ||
      parameters.acceleration_scales != scales.data)
    return Error{"capture_context_changed", "振动采样率或三轴比例在采集期间发生变化"};
  return std::nullopt;
}

} // namespace edgesense
