#include "sensor/waveform.hpp"
#include "sensor/catalog.hpp"
#include "sensor/iio.hpp"
#include "sensor/iio_session.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>

namespace edgesense {

namespace {
constexpr std::uint32_t manual_source = 2;

std::string route_error_code(const char *prefix, DeviceRole role, const char *suffix) {
  return std::string(prefix) + "_" + device_role_name(role) + "_" + suffix;
}

Result<WaveformStatus> parse_waveform_status(const std::string &text, DeviceRole role) {
  WaveformStatus status;
  const auto parsed_fields = parse_status_fields(text);
  if (!parsed_fields)
    return failure<WaveformStatus>(route_error_code("invalid", role, "status"), "驱动波形字段缺失、重复或格式无效");
  const auto &fields = *parsed_fields;
  const auto number = [&](const char *key, auto &destination) {
    const auto field = fields.find(key);
    if (field == fields.end()) return false;
    const auto &value = field->second;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), destination);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size();
  };
  if (!number("active_id", status.active_id) || !number("id", status.id) ||
      !number("source", status.source) || status.source > manual_source ||
      (status.id == 0) != (status.source == 0) ||
      !number("expected_samples", status.expected_samples) ||
      !number("published_samples", status.published_samples) || status.published_samples > status.expected_samples ||
      !number("sampling_rate_millihz", status.sampling_rate_millihz) ||
      !number("packets", status.packets) || !number("sequence_gaps", status.sequence_gaps) ||
      !number("crc_errors", status.crc_errors) || !number("frame_errors", status.frame_errors) ||
      !number("ignored_bytes", status.ignored_bytes) || !number("elapsed_ms", status.elapsed_ms) ||
      !number("error", status.error) || status.error > 0)
    return failure<WaveformStatus>(route_error_code("invalid", role, "status"), "驱动波形字段缺失、溢出或不一致");
  return {status, std::nullopt};
}

Result<WaveformStatus> read_waveform_status(IioDeviceIo &io, const std::filesystem::path &path, DeviceRole role) {
  const auto text = io.read_text(path);
  if (!text) return failure<WaveformStatus>(*text.error);
  return parse_waveform_status(*text.data, role);
}

Result<WaveformStatus> read_idle_manual_status(IioDeviceIo &io, const std::filesystem::path &endpoint,
    const WaveformRoute &route) {
  const auto status = read_waveform_status(io, endpoint / route.manual_status, route.role);
  if (status && status.data->active_id)
    return failure<WaveformStatus>("device_busy", "已有同路线手动任务");
  return status;
}

std::optional<Error> manual_schedule_error(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled) {
  const auto automatic = Error{route_error_code("automatic", role, "active"), "同路线自动采集与手动采集共享波形流"};
  if (state.requested_mode == device_role_name(role) || state.applied_mode == device_role_name(role))
    return automatic;
  if (state.requested_mode == "alternating" || state.applied_mode == "alternating") {
    if (state.config_pending())
      return Error{"driver_configuration_pending", "交替路线配置尚未生效，暂不能确认波形流归属"};
    if (!alternating_enabled || (*alternating_enabled != "0" && *alternating_enabled != "1"))
      return Error{"invalid_acquisition_status", "无法确认交替模式的路线开关"};
    if (*alternating_enabled == "1") return automatic;
  }
  if (state.idle_reason == "firmware_blocked" || state.idle_reason == "control_busy")
    return Error{"device_busy", "驱动正在执行固件或独占控制事务"};
  if (state.connection != "ready" || state.applied_mode == "none")
    return Error{"device_not_ready", "驱动尚未完成连接和配置"};
  return std::nullopt;
}

Result<AcquisitionSnapshot> read_schedule(IioDeviceIo &io, const DeviceMapping &mapping, const WaveformRoute &route) {
  const auto path = mapping.feature_path / "sensor_acquisition_status";
  auto snapshot = decode_acquisition_snapshot(io.read_text(path));
  if (!snapshot) return snapshot;
  std::optional<std::string> alternating;
  const auto &state = snapshot.data->state;
  if (state.requested_mode == "alternating" || state.applied_mode == "alternating") {
    alternating = io.read_text(mapping.feature_path / route.alternating_enable).data;
    auto confirmed = decode_acquisition_snapshot(io.read_text(path));
    if (!confirmed || confirmed.data->state.config_version != state.config_version ||
        confirmed.data->state.applied_config_version != state.applied_config_version)
      return failure<AcquisitionSnapshot>("capture_context_changed", "读取交替开关期间调度配置变化");
    snapshot = std::move(confirmed);
  }
  if (const auto error = manual_schedule_error(snapshot.data->state, route.role, alternating))
    return failure<AcquisitionSnapshot>(*error);
  return snapshot;
}

Result<std::string> read_clock(IioDeviceIo &io, const std::filesystem::path &endpoint) {
  const auto clock = io.read_text(endpoint / "current_timestamp_clock");
  if (!clock && clock.error->system_errno == ENOENT) return {std::string("unknown"), std::nullopt};
  return clock;
}

std::optional<Error> check_waveform_online(bool online, const std::optional<WaveformStatus> &status,
    DeviceRole role, bool in_progress = false) {
  if (!online) return Error{"offline", "设备尚未上线"};
  if (!status) return Error{route_error_code("invalid", role, "status"), "未读到有效波形状态"};
  if (status->active_id && !in_progress) return Error{"device_busy", "驱动正在执行同路线采集"};
  return std::nullopt;
}

bool matches_layout(const ScanLayout &layout, const WaveformRoute &route) {
  if (layout.fields.size() != route.fields.size()) return false;
  for (std::size_t index = 0; index < route.fields.size(); ++index) {
    const auto &field = layout.fields[index];
    const auto &expected = route.fields[index];
    if (field.spec.name != expected.name || field.spec.index != index ||
        field.type.value_bits != expected.bits || field.type.storage_bits != expected.bits ||
        field.type.right_shift || field.type.is_signed != expected.is_signed) return false;
  }
  return true;
}

template<typename Count>
bool read_count(const ScanRecord &record, const char *channel, Count &count) {
  const auto *value = scan_value<std::int64_t>(record, channel);
  if (!value || *value < std::numeric_limits<Count>::min() || *value > std::numeric_limits<Count>::max()) return false;
  count = static_cast<Count>(*value);
  return true;
}

bool append_payload(WaveformSamples &payload, const WaveformRoute &route, const ScanRecord &record) {
  if (auto *sound = std::get_if<SoundSamples>(&payload)) {
    std::int32_t count{};
    if (!read_count(record, route.fields.front().name, count)) return false;
    sound->push_back(count);
  } else {
    std::array<std::int16_t, 3> count{};
    for (std::size_t axis = 0; axis < count.size(); ++axis)
      if (!read_count(record, route.fields[axis].name, count[axis])) return false;
    std::get<VibrationSamples>(payload).counts.push_back(count);
  }
  return true;
}

std::optional<Error> append_record(WaveformBatch &batch, std::uint64_t &batch_id, std::size_t index,
    const WaveformRoute &route, const ScanRecord &record) {
  const auto metadata = route.fields.size() - 5;
  const auto *packet = scan_value<std::uint64_t>(record, route.fields[metadata].name);
  const auto *sample_index = scan_value<std::uint64_t>(record, route.fields[metadata + 1].name);
  const auto *record_id = scan_value<std::uint64_t>(record, route.fields[metadata + 2].name);
  const auto *source = scan_value<std::uint64_t>(record, route.fields[metadata + 3].name);
  const auto *timestamp = scan_value<std::int64_t>(record, route.fields[metadata + 4].name);
  if (!packet || !sample_index || !record_id || !source || !timestamp)
    return Error{route_error_code("invalid", route.role, "layout"), "记录缺少预期类型的扫描字段"};
  if (!*record_id || *source != manual_source || (batch_id && *record_id != batch_id))
    return Error{route_error_code("invalid", route.role, "batch_identity"), "波形记录混入另一批次或其他来源"};
  if (*packet != index / waveform_samples_per_packet || *sample_index != index % waveform_samples_per_packet ||
      *timestamp <= 0 || *timestamp < batch.last_iio_timestamp_ns || !append_payload(batch.samples, route, record))
    return Error{route_error_code("invalid", route.role, "samples"), "波形包序、样本或 IIO 时间戳校验失败"};
  batch_id = *record_id;
  if (!index) batch.first_iio_timestamp_ns = *timestamp;
  batch.last_iio_timestamp_ns = *timestamp;
  return std::nullopt;
}

bool complete_batch(const WaveformStatus &status, std::uint64_t batch_id, std::uint64_t previous_id,
    const WaveformParameters &parameters) {
  return !status.active_id && status.id == batch_id && status.id > previous_id &&
      status.source == manual_source && status.expected_samples == parameters.sample_count &&
      status.published_samples == parameters.sample_count &&
      status.packets == parameters.sample_count / waveform_samples_per_packet &&
      !status.sequence_gaps && !status.crc_errors && !status.ignored_bytes && !status.frame_errors && !status.error;
}
} // namespace

std::optional<WaveformStatus> observe_waveform_status(AttributeReader &reader, DeviceRole role) {
  const auto *attribute = waveform_route(role).status;
  const auto text = reader.read(role, attribute);
  if (!text) return std::nullopt;
  auto status = parse_waveform_status(*text.data, role);
  if (!status) reader.record_validation_error(attribute_key(role, attribute), *status.error);
  return status.data;
}

std::optional<Error> waveform_capture_precondition(const DeviceObservation &device, DeviceRole role, bool in_progress) {
  if (const auto error = check_waveform_online(device.online, device.waveform(role).status, role, in_progress))
    return error;
  const auto text = [&](const std::string &key) -> std::optional<std::string> {
    const auto value = device.properties.find(key);
    if (value == device.properties.end() || value->second.error) return std::nullopt;
    return value->second.text;
  };
  const auto buffer = text(attribute_key(role, "buffer/enable"));
  if (!buffer) return Error{"buffer_state_unknown", "无法确认波形 Buffer 状态"};
  if (*buffer != "0" && !(in_progress && *buffer == "1"))
    return Error{"external_buffer_active", "波形 Buffer 已有消费者"};
  if (!device.acquisition) {
    const auto status = device.properties.find("feature/sensor_acquisition_status");
    if (status != device.properties.end() && status->second.error &&
        status->second.error->code == "invalid_acquisition_status") return status->second.error;
    return Error{"acquisition_status_unavailable", "驱动调度状态不可用"};
  }
  return manual_schedule_error(device.acquisition->state, role,
      text(attribute_key(DeviceRole::feature, waveform_route(role).alternating_enable)));
}

WaveformCaptureOutcome capture_waveform(IioDeviceIo &io, const DeviceMapping &mapping,
    const DeviceOperation &task, const std::atomic<bool> &stopping, const std::string &expected_identity,
    const CaptureDeadlineObserver &on_deadline, std::optional<std::chrono::milliseconds> timeout_override) {
  const auto role = task.report.route;
  WaveformCaptureOutcome outcome;
  std::shared_ptr<WaveformBatch> batch;
  run_operation(outcome.report, role, OperationKind::batch_capture,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
    if (role == DeviceRole::feature || !model_supports_role(mapping.model, role))
      return Error{"model_not_supported", "此型号或端点不支持该波形采集"};
    if (mapping.feature_path.empty()) return Error{"device_missing", "设备控制节点缺失"};
    const auto &route = waveform_route(role);
    const auto &endpoint = role_path(mapping, role);
    // 振动准备阶段的采样率读回可能排在驱动的异路线采集之后。
    const auto preparation_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{120};
    if (on_deadline) on_deadline(preparation_deadline);
    const auto preparation_error = [&]() -> std::optional<Error> {
      if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
      if (std::chrono::steady_clock::now() >= preparation_deadline)
        return Error{"capture_timeout", "波形采集准备超时，尚未触发"};
      return std::nullopt;
    };
    IioSession session(io, mapping, role, operation);
    if (const auto error = session.acquire(expected_identity)) return error;
    const auto online = io.read_text(mapping.feature_path / "sensor_online");
    if (!online) return online.error;
    const auto status = read_waveform_status(io, endpoint / route.status, role);
    if (!status) return status.error;
    if (const auto error = check_waveform_online(*online.data == "1", status.data, role)) return error;
    if (const auto manual = read_idle_manual_status(io, endpoint, route); !manual) return manual.error;
    const auto before = read_schedule(io, mapping, route);
    if (!before) return before.error;
    operation.before(*before.data);

    const auto plan = read_waveform_parameters(io, mapping, role, task.request.requested_value);
    if (!plan) return plan.error;
    const auto &parameters = *plan.data;
    const auto initial_clock = read_clock(io, endpoint);
    if (!initial_clock) return initial_clock.error;
    if (const auto error = preparation_error()) return error;
    std::vector<std::string> channels;
    for (const auto &field : route.fields) channels.emplace_back(field.name);
    if (const auto error = session.configure(channels, parameters.buffer_length, 1)) return error;
    if (!matches_layout(session.layout(), route))
      return Error{route_error_code("invalid", role, "layout"), "扫描字段编码与驱动合约不符"};
    const auto confirm_schedule = [&](bool finished) -> std::optional<Error> {
      const auto current = read_schedule(io, mapping, route);
      if (!current) return current.error;
      if (finished) operation.after(*current.data);
      if (current.data->state.config_version != before.data->state.config_version ||
          current.data->state.requested_mode != before.data->state.requested_mode)
        return Error{"capture_context_changed", "任务期间驱动配置发生变化"};
      return std::nullopt;
    };
    if (const auto error = session.start_stream([&] { return confirm_schedule(false); })) return error;
    if (const auto error = confirm_schedule(false)) return error;
    const auto previous = read_idle_manual_status(io, endpoint, route);
    if (!previous) return previous.error;
    if (const auto error = preparation_error()) return error;

    batch = std::make_shared<WaveformBatch>();
    if (parameters.acceleration_scales) {
      auto &raw = batch->samples.emplace<VibrationSamples>();
      raw.scales = *parameters.acceleration_scales;
      raw.counts.reserve(parameters.sample_count);
    } else {
      batch->samples.emplace<SoundSamples>().reserve(parameters.sample_count);
    }
    const auto value = role == DeviceRole::raw ? std::to_string(parameters.sample_count) : std::string("1");
    const auto deadline = std::chrono::steady_clock::now() + timeout_override.value_or(parameters.timeout);
    if (on_deadline) on_deadline(deadline);
    std::uint64_t batch_id = 0;
    std::size_t index = 0;
    operation.phase(OperationPhase::reading);
    if (const auto error = session.capture_with_blocking_trigger(parameters.sample_count, stopping, deadline,
        [&] { return io.write_text(mapping.feature_path / route.trigger, value); },
        [&](const ScanRecord &record) { return append_record(*batch, batch_id, index++, route, record); })) {
      if (role == DeviceRole::raw && error->system_errno == EOPNOTSUPP)
        return Error{"raw_capture_not_supported", "驱动拒绝振动采集，请核对当前采样率、波特率及串口格式", EOPNOTSUPP};
      return error;
    }

    if (const auto error = confirm_schedule(true)) return error;
    const auto final_clock = read_clock(io, endpoint);
    if (!final_clock || final_clock.data != initial_clock.data)
      return Error{"capture_context_changed", "IIO 时间戳时钟发生变化"};
    const auto completed = read_waveform_status(io, endpoint / route.manual_status, role);
    if (!completed) return completed.error;
    const auto &quality = *completed.data;
    if (!complete_batch(quality, batch_id, std::max(previous.data->id, status.data->id), parameters))
      return Error{route_error_code("invalid", role, "quality"), "驱动完成状态与本次完整批次不一致"};
    if (const auto error = verify_waveform_parameters(io, mapping, role, parameters, quality)) return error;
    if (const auto error = confirm_schedule(false)) return error;
    batch->id = task.id + "-" + device_role_name(role);
    batch->operation_id = task.id;
    batch->revision = task.request.expected_revision;
    batch->device_generation = task.request.expected_device_generation;
    batch->source_clock = *initial_clock.data;
    batch->sample_rate_hz = quality.sampling_rate_millihz / 1000.0;
    batch->quality = quality;
    batch->completed_at = utc_now();
    return std::nullopt;
  });
  if (outcome.report.succeeded()) outcome.batch = std::move(batch);
  return outcome;
}

} // namespace edgesense
