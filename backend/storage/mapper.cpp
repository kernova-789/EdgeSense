#include "storage/mapper.hpp"

#include <cmath>

namespace edgesense {

namespace {

void append_le16(edgesense::replay::Bytes &out, std::int16_t value) {
  const auto raw = static_cast<std::uint16_t>(value);
  out.push_back(static_cast<std::uint8_t>(raw & 0xffu));
  out.push_back(static_cast<std::uint8_t>((raw >> 8) & 0xffu));
}

void append_le32(edgesense::replay::Bytes &out, std::int32_t value) {
  const auto raw = static_cast<std::uint32_t>(value);
  out.push_back(static_cast<std::uint8_t>(raw & 0xffu));
  out.push_back(static_cast<std::uint8_t>((raw >> 8) & 0xffu));
  out.push_back(static_cast<std::uint8_t>((raw >> 16) & 0xffu));
  out.push_back(static_cast<std::uint8_t>((raw >> 24) & 0xffu));
}

std::size_t estimate_record_bytes(const edgesense::replay::Record &record) {
  std::size_t total = 128 + record.id.size() + record.sensor_id.size() +
      record.data_type.size() + record.unit.size() + record.encoding.size() +
      record.source.size() + record.batch_id.size();
  if (const auto *bytes = std::get_if<edgesense::replay::Bytes>(&record.value))
    total += bytes->size();
  for (const auto &[k, v] : record.metadata)
    total += k.size() + v.size() + 8;
  return total;
}

} // namespace

std::optional<std::size_t> estimate_feature_batch_bytes(
    const SensorConfig &sensor,
    const FeatureObservation &feature,
    const std::string &device_generation,
    const std::string &batch_token) {
  if (!feature.report.succeeded() || sensor.id.empty() || batch_token.empty())
    return std::nullopt;
  const std::size_t base_meta = 220 + sensor.id.size() * 3 + batch_token.size() * 2 +
      sensor.model.size() + sensor.port.size() + sensor.revision.size() + device_generation.size();
  std::size_t total = 0;
  std::size_t count = 0;
  for (const auto &[channel, measurement] : feature.measurements) {
    if (!measurement.quantity || !std::isfinite(measurement.quantity->output_value) ||
        measurement.quantity->output_unit == Unit::device_defined)
      continue;
    ++count;
    total += base_meta + channel.size() * 2;
  }
  if (count == 0) return std::nullopt;
  return total;
}

std::optional<std::size_t> estimate_waveform_batch_bytes(
    const SensorConfig &sensor,
    DeviceRole role,
    const WaveformBatch &waveform) {
  if (sensor.id.empty() || waveform.id.empty() ||
      !std::isfinite(waveform.sample_rate_hz) || waveform.sample_rate_hz <= 0.0)
    return std::nullopt;

  std::size_t payload_bytes = 0;
  if (const auto *vib = std::get_if<VibrationSamples>(&waveform.samples)) {
    if (vib->counts.empty()) return std::nullopt;
    for (double scale : vib->scales)
      if (!std::isfinite(scale) || scale <= 0.0) return std::nullopt;
    payload_bytes = vib->counts.size() * 6u;
  } else {
    const auto &snd = std::get<SoundSamples>(waveform.samples);
    if (snd.empty()) return std::nullopt;
    payload_bytes = snd.size() * 4u;
  }

  const std::size_t overhead = 512 + sensor.id.size() * 2 + waveform.id.size() * 2 +
      sensor.model.size() + sensor.port.size() + waveform.revision.size() +
      waveform.device_generation.size() + waveform.operation_id.size() +
      std::string_view(device_role_name(role)).size();
  return payload_bytes + overhead;
}

std::optional<PreparedStorageBatch> map_feature_observation(
    const SensorConfig &sensor,
    const FeatureObservation &feature,
    const std::string &device_generation,
    const std::string &batch_token,
    bool manual_capture,
    std::int64_t created_at_us) {
  if (!feature.report.succeeded() || sensor.id.empty() || batch_token.empty())
    return std::nullopt;

  std::int64_t sample_utc_us = created_at_us;
  if (feature.estimated_sample_utc_us && *feature.estimated_sample_utc_us >= 0) {
    sample_utc_us = *feature.estimated_sample_utc_us;
  } else if (const auto parsed = parse_utc_microseconds(feature.estimated_sample_at)) {
    sample_utc_us = *parsed;
  } else if (feature.sample_age_ms) {
    sample_utc_us = std::max<std::int64_t>(
        0, created_at_us - static_cast<std::int64_t>(*feature.sample_age_ms) * 1000LL);
  }

  PreparedStorageBatch batch;
  batch.key = {sensor.id + "/feature-batch/" + batch_token, std::max<std::int64_t>(0, created_at_us)};

  edgesense::replay::SignalClockInfo clock;
  clock.anchor = edgesense::replay::SignalTimeAnchor::host_receive;
  clock.domain = edgesense::replay::SignalClockDomain::host_receive;
  clock.synchronized = false;

  const std::string source = manual_capture ? "manual" : "automatic";
  const std::string cfg_ver = feature.report.after_state ?
      std::to_string(feature.report.after_state->state.config_version) : "0";

  for (const auto &[channel, measurement] : feature.measurements) {
    if (!measurement.quantity || !std::isfinite(measurement.quantity->output_value) ||
        measurement.quantity->output_unit == Unit::device_defined)
      continue;

    edgesense::replay::Record record;
    record.id = sensor.id + "/feature/" + batch_token + "/" + channel;
    record.sensor_id = sensor.id;
    record.data_type = channel;
    record.unit = unit_symbol(measurement.quantity->output_unit);
    record.timestamp = sample_utc_us;
    record.value = measurement.quantity->output_value;
    record.quality = edgesense::replay::Quality::good;
    record.duration_us = 0;
    record.source = source;
    record.batch_id = batch.key.id;
    record.metadata = {
        {"model", sensor.model},
        {"port", sensor.port},
        {"revision", sensor.revision},
        {"config_version", cfg_ver},
    };
    if (!device_generation.empty())
      record.metadata["device_generation"] = device_generation;
    edgesense::replay::apply_signal_metadata(record, clock);

    batch.estimated_bytes += estimate_record_bytes(record);
    batch.records.push_back(std::move(record));
  }

  if (batch.records.empty()) return std::nullopt;
  return batch;
}

std::optional<PreparedStorageBatch> map_waveform_batch(
    const SensorConfig &sensor,
    DeviceRole role,
    const WaveformBatch &waveform,
    std::int64_t created_at_us) {
  if (sensor.id.empty() || waveform.id.empty() ||
      !std::isfinite(waveform.sample_rate_hz) || waveform.sample_rate_hz <= 0.0)
    return std::nullopt;

  edgesense::replay::Record record;
  record.id = sensor.id + "/" + device_role_name(role) + "/" + waveform.id;
  record.sensor_id = sensor.id;
  record.unit = "count";
  record.quality = edgesense::replay::Quality::good;
  record.sample_rate_hz = waveform.sample_rate_hz;
  record.source = waveform_source_name(waveform.source);
  record.batch_id = waveform.id;
  record.metadata = {
      {"model", sensor.model},
      {"port", sensor.port},
      {"revision", waveform.revision.empty() ? sensor.revision : waveform.revision},
      {"driver_batch_id", std::to_string(waveform.quality.id)},
      {"packets", std::to_string(waveform.quality.packets)},
      {"source_clock", waveform.source_clock.empty() ? "unknown" : waveform.source_clock},
      {"first_iio_timestamp_ns", std::to_string(waveform.first_iio_timestamp_ns)},
      {"last_iio_timestamp_ns", std::to_string(waveform.last_iio_timestamp_ns)},
  };
  if (!waveform.device_generation.empty())
    record.metadata["device_generation"] = waveform.device_generation;
  if (!waveform.operation_id.empty())
    record.metadata["operation_id"] = waveform.operation_id;

  std::size_t sample_count = 0;
  edgesense::replay::Bytes payload;
  if (const auto *vib = std::get_if<VibrationSamples>(&waveform.samples)) {
    if (vib->counts.empty()) return std::nullopt;
    for (double scale : vib->scales)
      if (!std::isfinite(scale) || scale <= 0.0) return std::nullopt;
    sample_count = vib->counts.size();
    payload.reserve(sample_count * 6u);
    for (const auto &frame : vib->counts) {
      append_le16(payload, frame[0]);
      append_le16(payload, frame[1]);
      append_le16(payload, frame[2]);
    }
    record.data_type = "vibration_waveform";
    record.encoding = "s16le";
    record.metadata["channels"] = "3";
    record.metadata["channel_names"] = "x,y,z";
    edgesense::replay::apply_channel_calibration(record, "x", {vib->scales[0], 0.0, "m/s²"});
    edgesense::replay::apply_channel_calibration(record, "y", {vib->scales[1], 0.0, "m/s²"});
    edgesense::replay::apply_channel_calibration(record, "z", {vib->scales[2], 0.0, "m/s²"});
  } else {
    const auto &snd = std::get<SoundSamples>(waveform.samples);
    if (snd.empty()) return std::nullopt;
    sample_count = snd.size();
    payload.reserve(sample_count * 4u);
    for (std::int32_t s : snd) append_le32(payload, s);
    record.data_type = "sound_waveform";
    record.encoding = "s32le";
    record.metadata["channels"] = "1";
    record.metadata["channel_names"] = "sound";
  }

  const long double span_us = static_cast<long double>(sample_count) * 1000000.0L /
      static_cast<long double>(waveform.sample_rate_hz);
  const auto duration_us = std::max<edgesense::replay::Timestamp>(
      1, static_cast<edgesense::replay::Timestamp>(std::ceil(span_us)));
  record.duration_us = duration_us;

  // 驱动在完整接收整批样本后才通过 iio_get_time_ns() 推入 IIO 缓冲，且声音与振动采样率均来自型号/寄存器标称表：
  // 统一以主机接收完成时刻回推 duration_us 作为归档区间起点，明确标记 host_receive、未硬件同步与 nominal 采样率。
  edgesense::replay::SignalClockInfo clock;
  clock.anchor = edgesense::replay::SignalTimeAnchor::host_receive;
  clock.domain = edgesense::replay::SignalClockDomain::host_receive;
  clock.rate_source = edgesense::replay::SignalRateSource::nominal;
  clock.nominal_rate_hz = waveform.sample_rate_hz;
  clock.effective_rate_hz = waveform.sample_rate_hz;
  clock.synchronized = false;

  std::int64_t receive_utc_us = created_at_us;
  if (waveform.source_clock == "realtime" && waveform.last_iio_timestamp_ns > 0) {
    receive_utc_us = waveform.last_iio_timestamp_ns / 1000LL;
  } else if (waveform.source_clock == "realtime" && waveform.first_iio_timestamp_ns > 0) {
    receive_utc_us = waveform.first_iio_timestamp_ns / 1000LL;
  } else if (waveform.completed_utc_us && *waveform.completed_utc_us > 0) {
    receive_utc_us = *waveform.completed_utc_us;
  } else if (const auto parsed = parse_utc_microseconds(waveform.completed_at)) {
    receive_utc_us = *parsed;
  }
  record.timestamp = std::max<edgesense::replay::Timestamp>(0, receive_utc_us - duration_us);
  edgesense::replay::apply_signal_metadata(record, clock);
  record.value = std::move(payload);

  PreparedStorageBatch out;
  out.key = {sensor.id + "/waveform-batch/" + waveform.id, std::max<std::int64_t>(0, created_at_us)};
  out.estimated_bytes = estimate_record_bytes(record);
  out.records.push_back(std::move(record));
  return out;
}

} // namespace edgesense
