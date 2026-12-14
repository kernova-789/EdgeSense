#include "sensor/waveform/waveform.hpp"
#include "sensor/catalog/catalog.hpp"
#include "sensor/iio/iio_session.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace edgesense {

namespace {
constexpr std::uint32_t automatic_source = static_cast<std::uint32_t>(WaveformSource::automatic);
constexpr std::uint32_t manual_source = static_cast<std::uint32_t>(WaveformSource::manual);

// 按路线拼接错误码，例 "invalid_raw_status" 或 "automatic_sound_active"。
std::string route_error_code(const char *prefix, DeviceRole role, const char *suffix) {
  return std::string(prefix) + "_" + device_role_name(role) + "_" + suffix;
}

// 将单个字符串词元严格解析为指定整数类型，拒绝溢出与尾随垃圾字符。
template <typename Integer>
bool parse_token_number(const std::string &value, Integer &destination) {
  const auto parsed = std::from_chars(value.data(), value.data() + value.size(), destination);
  return !value.empty() && parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size();
}

// 从 sysfs 读取波形状态节点并解析为 WaveformStatus。
Result<WaveformStatus> read_waveform_status(IioDeviceIo &io, const std::filesystem::path &path, DeviceRole role) {
  const auto text = io.read_text(path);
  if (!text) return failure<WaveformStatus>(*text.error);
  return parse_waveform_status(*text.data, role);
}

// 从 sysfs 读取波形历史表节点并解析为 WaveformHistory。
Result<WaveformHistory> read_waveform_history(IioDeviceIo &io, const std::filesystem::path &path, DeviceRole role) {
  const auto text = io.read_text(path);
  if (!text) return failure<WaveformHistory>(*text.error);
  return parse_waveform_history(*text.data, role);
}

// 读取手动采集状态，并确认它当前处于空闲状态（无在途手动任务）。
Result<WaveformStatus> read_idle_manual_status(IioDeviceIo &io, const std::filesystem::path &endpoint,
    const WaveformRoute &route) {
  const auto status = read_waveform_status(io, endpoint / route.manual_status, route.role);
  if (status && status.data->active_id)
    return failure<WaveformStatus>("device_busy", "已有同路线手动任务");
  return status;
}

// 检查驱动是否被固件升级/独占控制阻塞，或尚未完成连接就绪。
std::optional<Error> common_schedule_error(const AcquisitionState &state) {
  if (state.idle_reason == "firmware_blocked" || state.idle_reason == "control_busy")
    return Error{"device_busy", "驱动正在执行固件或独占控制事务"};
  if (state.connection != "ready" || state.applied_mode == "none")
    return Error{"device_not_ready", "驱动尚未完成连接和配置"};
  return std::nullopt;
}

// 检查手动波形采集是否与同路线自动采集冲突（未接管共享流时拒绝），并复核公共调度状态。
std::optional<Error> manual_schedule_error(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled, bool stream_owned) {
  if (!stream_owned) {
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
  }
  return common_schedule_error(state);
}

// 读取并校验驱动调度状态快照（交替模式下同步读取并复核路线开关），确认允许手动采集。
Result<AcquisitionSnapshot> read_schedule(IioDeviceIo &io, const DeviceMapping &mapping,
    const WaveformRoute &route, bool stream_owned = false) {
  const auto path = mapping.feature_path / "sensor_acquisition_status";
  auto snapshot = decode_acquisition_snapshot(io.read_text(path));
  if (!snapshot) return snapshot;
  std::optional<std::string> alternating;
  const auto &state = snapshot.data->state;
  if (!stream_owned && (state.requested_mode == "alternating" || state.applied_mode == "alternating")) {
    alternating = io.read_text(mapping.feature_path / route.alternating_enable).data;
    auto confirmed = decode_acquisition_snapshot(io.read_text(path));
    if (!confirmed || confirmed.data->state.config_version != state.config_version ||
        confirmed.data->state.applied_config_version != state.applied_config_version)
      return failure<AcquisitionSnapshot>("capture_context_changed", "读取交替开关期间调度配置变化");
    snapshot = std::move(confirmed);
  }
  if (const auto error = manual_schedule_error(snapshot.data->state, route.role, alternating, stream_owned))
    return failure<AcquisitionSnapshot>(*error);
  return snapshot;
}

// 读取端点时间戳时钟名称（current_timestamp_clock），节点缺失时回退返回 "unknown"。
Result<std::string> read_clock(IioDeviceIo &io, const std::filesystem::path &endpoint) {
  const auto clock = io.read_text(endpoint / "current_timestamp_clock");
  if (!clock && clock.error->system_errno == ENOENT) return {std::string("unknown"), std::nullopt};
  return clock;
}

// 检查设备是否在线、波形状态是否有效，且驱动未处于非本方持有的同路线忙碌状态。
std::optional<Error> check_waveform_online(bool online, const std::optional<WaveformStatus> &status,
    DeviceRole role, bool in_progress = false, bool stream_owned = false) {
  if (!online) return Error{"offline", "设备尚未上线"};
  if (!status) return Error{route_error_code("invalid", role, "status"), "未读到有效波形状态"};
  if (status->active_id && !in_progress && !stream_owned)
    return Error{"device_busy", "驱动正在执行同路线采集"};
  return std::nullopt;
}

// 核对 IIO 扫描布局的字段名、顺序、位宽、移位及符号是否与驱动波形合约完全一致。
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

// 从扫描记录指定位置取出有符号整数，并校验其未超出目标计数类型 Count 的范围。
template<typename Count>
bool read_count_at(const ScanRecord &record, std::size_t field_index, Count &count) {
  const auto *value = scan_value_at<std::int64_t>(record, field_index);
  if (!value || *value < std::numeric_limits<Count>::min() || *value > std::numeric_limits<Count>::max()) return false;
  count = static_cast<Count>(*value);
  return true;
}

// 将单条扫描记录中的声音（int32）或三轴振动（3×int16）原始计数追加到样本负载。
bool append_payload(WaveformSamples &payload, const ScanRecord &record) {
  if (auto *sound = std::get_if<SoundSamples>(&payload)) {
    std::int32_t count{};
    if (!read_count_at(record, 0, count)) return false;
    sound->push_back(count);
  } else {
    std::array<std::int16_t, 3> count{};
    for (std::size_t axis = 0; axis < count.size(); ++axis)
      if (!read_count_at(record, axis, count[axis])) return false;
    std::get<VibrationSamples>(payload).counts.push_back(count);
  }
  return true;
}

// 返回当前波形样本负载中已累积的采样点数。
std::size_t payload_sample_count(const WaveformSamples &payload) {
  if (const auto *sound = std::get_if<SoundSamples>(&payload)) return sound->size();
  return std::get<VibrationSamples>(payload).counts.size();
}

// 校验单条扫描记录的批次号、来源、包序、点序及正非递减时间戳，通过后追加样本数据。
std::optional<Error> append_record(WaveformBatch &batch, std::uint64_t &batch_id, std::size_t index,
    const WaveformRoute &route, const ScanRecord &record, std::uint32_t expected_source = manual_source) {
  const auto metadata = route.fields.size() - 5;
  const auto *packet = scan_value_at<std::uint64_t>(record, metadata);
  const auto *sample_index = scan_value_at<std::uint64_t>(record, metadata + 1);
  const auto *record_id = scan_value_at<std::uint64_t>(record, metadata + 2);
  const auto *source = scan_value_at<std::uint64_t>(record, metadata + 3);
  const auto *timestamp = scan_value_at<std::int64_t>(record, metadata + 4);
  if (!packet || !sample_index || !record_id || !source || !timestamp)
    return Error{route_error_code("invalid", route.role, "layout"), "记录缺少预期类型的扫描字段"};
  if (!*record_id || *source != expected_source || (batch_id && *record_id != batch_id))
    return Error{route_error_code("invalid", route.role, "batch_identity"), "波形记录混入另一批次或其他来源"};
  if (*packet != index / waveform_samples_per_packet || *sample_index != index % waveform_samples_per_packet ||
      *timestamp <= 0 || *timestamp < batch.last_iio_timestamp_ns || !append_payload(batch.samples, record))
    return Error{route_error_code("invalid", route.role, "samples"), "波形包序、样本或 IIO 时间戳校验失败"};
  batch_id = *record_id;
  if (!index) batch.first_iio_timestamp_ns = *timestamp;
  batch.last_iio_timestamp_ns = *timestamp;
  return std::nullopt;
}

// 核对手动采集完成状态是否与本次预期批次号、点数、包数一致，且零丢包零错误。
bool complete_batch(const WaveformStatus &status, std::uint64_t batch_id, std::uint64_t previous_id,
    const WaveformParameters &parameters) {
  return !status.active_id && status.id == batch_id && status.id > previous_id &&
      status.source == manual_source && status.expected_samples == parameters.sample_count &&
      status.published_samples == parameters.sample_count &&
      status.packets == parameters.sample_count / waveform_samples_per_packet &&
      !status.sequence_gaps && !status.crc_errors && !status.ignored_bytes && !status.frame_errors && !status.error;
}

// 校验连续流中已完成批次（自动或手动）的点数、包数、采样率及质量计数是否全部正常。
bool valid_completed_quality(const WaveformStatus &status, std::uint64_t batch_id, std::uint32_t source,
    std::size_t sample_count, DeviceRole role) {
  return status.id == batch_id && status.source == source &&
      status.expected_samples == sample_count && status.published_samples == sample_count &&
      status.packets == sample_count / waveform_samples_per_packet &&
      valid_waveform_sampling_rate_millihz(role, status.sampling_rate_millihz) &&
      !status.sequence_gaps && !status.crc_errors && !status.ignored_bytes && !status.frame_errors && !status.error;
}

// 从历史表或对应状态节点查找指定 batch_id 的完成记录；仍在发布中时短暂重读一次。
std::optional<WaveformStatus> lookup_batch_status(IioDeviceIo &io, const std::filesystem::path &endpoint,
    const WaveformRoute &route, std::uint64_t batch_id, std::uint32_t source) {
  for (unsigned attempt = 0; attempt < 4; ++attempt) {
    const auto history = read_waveform_history(io, endpoint / route.history, route.role);
    if (history) {
      for (const auto &entry : history.data->entries)
        if (entry.result.id == batch_id) return entry.result;
    }
    const auto *status_name = source == manual_source ? route.manual_status : route.status;
    const auto status = read_waveform_status(io, endpoint / status_name, route.role);
    if (status && status.data->id == batch_id && status.data->active_id != batch_id) return *status.data;
    const auto latest = read_waveform_status(io, endpoint / route.status, route.role);
    if (latest && latest.data->id == batch_id && latest.data->active_id != batch_id && source == automatic_source)
      return *latest.data;
    if (!latest || latest.data->active_id != batch_id) break;
    std::this_thread::sleep_for(std::chrono::milliseconds{2});
  }
  return std::nullopt;
}

} // namespace

// 解析单行 key=value 波形状态文本（*_capture_status），并校验各字段取值不变量。
Result<WaveformStatus> parse_waveform_status(const std::string &text, DeviceRole role) {
  WaveformStatus status;
  const auto parsed_fields = parse_status_fields(text);
  if (!parsed_fields)
    return failure<WaveformStatus>(route_error_code("invalid", role, "status"), "驱动波形字段缺失、重复或格式无效");
  const auto &fields = *parsed_fields;
  const auto number = [&](const char *key, auto &destination) {
    const auto field = fields.find(key);
    if (field == fields.end()) return false;
    return parse_token_number(field->second, destination);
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

// 解析多行波形历史表文本（*_capture_history），严格校验列名、序号连续性与各行字段。
Result<WaveformHistory> parse_waveform_history(const std::string &text, DeviceRole role) {
  const auto invalid_history = [&]() -> Result<WaveformHistory> {
    return failure<WaveformHistory>(route_error_code("invalid", role, "history"), "驱动波形历史格式或序号无效");
  };
  std::istringstream lines(text);
  std::string header_seq, columns;
  if (!std::getline(lines, header_seq) || !std::getline(lines, columns)) return invalid_history();
  const auto seq_fields = parse_status_fields(header_seq);
  if (!seq_fields || seq_fields->size() != 2 || !seq_fields->count("first_seq") || !seq_fields->count("last_seq"))
    return invalid_history();
  WaveformHistory history;
  if (!parse_token_number(seq_fields->at("first_seq"), history.first_sequence) ||
      !parse_token_number(seq_fields->at("last_seq"), history.last_sequence))
    return invalid_history();
  if (columns != "seq id source expected_samples published_samples sampling_rate_millihz packets sequence_gaps crc_errors frame_errors ignored_bytes elapsed_ms error")
    return invalid_history();
  if ((history.first_sequence == 0) != (history.last_sequence == 0) ||
      (history.first_sequence != 0 && history.last_sequence < history.first_sequence) ||
      (history.first_sequence != 0 && history.last_sequence - history.first_sequence + 1 > 16))
    return invalid_history();

  std::string row;
  std::uint64_t expected_seq = history.first_sequence;
  while (std::getline(lines, row)) {
    if (row.empty()) continue;
    if (history.first_sequence == 0 || expected_seq > history.last_sequence) return invalid_history();
    std::istringstream tokens(row);
    WaveformHistoryEntry entry;
    std::string extra;
    std::array<std::string, 13> parts{};
    for (auto &part : parts)
      if (!(tokens >> part)) return invalid_history();
    if (tokens >> extra) return invalid_history();
    if (!parse_token_number(parts[0], entry.sequence) || entry.sequence != expected_seq ||
        !parse_token_number(parts[1], entry.result.id) || entry.result.id == 0 ||
        !parse_token_number(parts[2], entry.result.source) || entry.result.source == 0 ||
        entry.result.source > manual_source ||
        !parse_token_number(parts[3], entry.result.expected_samples) ||
        !parse_token_number(parts[4], entry.result.published_samples) ||
        entry.result.published_samples > entry.result.expected_samples ||
        !parse_token_number(parts[5], entry.result.sampling_rate_millihz) ||
        !parse_token_number(parts[6], entry.result.packets) ||
        !parse_token_number(parts[7], entry.result.sequence_gaps) ||
        !parse_token_number(parts[8], entry.result.crc_errors) ||
        !parse_token_number(parts[9], entry.result.frame_errors) ||
        !parse_token_number(parts[10], entry.result.ignored_bytes) ||
        !parse_token_number(parts[11], entry.result.elapsed_ms) ||
        !parse_token_number(parts[12], entry.result.error) || entry.result.error > 0)
      return invalid_history();
    history.entries.push_back(entry);
    ++expected_seq;
  }
  if ((history.first_sequence == 0 && !history.entries.empty()) ||
      (history.first_sequence != 0 && expected_seq != history.last_sequence + 1))
    return invalid_history();
  return {std::move(history), std::nullopt};
}

// 通过 AttributeReader 读回并解析综合波形状态节点，格式无效时登记校验错误。
std::optional<WaveformStatus> observe_waveform_status(AttributeReader &reader, DeviceRole role) {
  const auto *attribute = waveform_route(role).status;
  const auto text = reader.read(role, attribute);
  if (!text) return std::nullopt;
  auto status = parse_waveform_status(*text.data, role);
  if (!status) reader.record_validation_error(attribute_key(role, attribute), *status.error);
  return status.data;
}

// 周期观察并解析指定波形路线的综合状态、手动状态与历史表，写入目标观测结果。
void observe_waveform_telemetry(AttributeReader &reader, DeviceRole role, WaveformObservation &target) {
  const auto &route = waveform_route(role);
  target.status = observe_waveform_status(reader, role);
  if (const auto manual_text = reader.read(role, route.manual_status)) {
    auto parsed = parse_waveform_status(*manual_text.data, role);
    if (!parsed) reader.record_validation_error(attribute_key(role, route.manual_status), *parsed.error);
    target.manual_status = parsed.data;
  }
  if (const auto history_text = reader.read(role, route.history)) {
    auto parsed = parse_waveform_history(*history_text.data, role);
    if (!parsed) reader.record_validation_error(attribute_key(role, route.history), *parsed.error);
    target.history = std::move(parsed.data);
  }
}

// 判断当前驱动调度模式（含交替模式开关）是否选中了该路线的自动波形采集。
bool schedule_selects_waveform_automatic(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled) {
  if (role == DeviceRole::feature) return false;
  const char *name = device_role_name(role);
  if (state.requested_mode == name || state.applied_mode == name) return true;
  if (state.requested_mode == "alternating" || state.applied_mode == "alternating")
    return alternating_enabled && *alternating_enabled == "1";
  return false;
}

// 依据内存观测快照检查手动波形采集前置条件（在线、状态、Buffer 占用与调度冲突）。
std::optional<Error> waveform_capture_precondition(const DeviceObservation &device, DeviceRole role,
    bool in_progress, bool stream_owned) {
  if (const auto error = check_waveform_online(device.online, device.waveform(role).status, role,
                                                in_progress, stream_owned))
    return error;
  const auto text = [&](const std::string &key) -> std::optional<std::string> {
    const auto value = device.properties.find(key);
    if (value == device.properties.end() || value->second.error) return std::nullopt;
    return value->second.text;
  };
  const auto buffer = text(attribute_key(role, "buffer/enable"));
  if (!buffer) return Error{"buffer_state_unknown", "无法确认波形 Buffer 状态"};
  if (*buffer != "0" && !((in_progress || stream_owned) && *buffer == "1"))
    return Error{"external_buffer_active", "波形 Buffer 已有消费者"};
  if (!device.acquisition) {
    const auto status = device.properties.find("feature/sensor_acquisition_status");
    if (status != device.properties.end() && status->second.error &&
        status->second.error->code == "invalid_acquisition_status") return status->second.error;
    return Error{"acquisition_status_unavailable", "驱动调度状态不可用"};
  }
  return manual_schedule_error(device.acquisition->state, role,
      text(attribute_key(DeviceRole::feature, waveform_route(role).alternating_enable)), stream_owned);
}

// 无共享自动流时，独占打开 IIO 会话执行单批手动波形采集、逐点校验并验收完成质量。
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
    batch->source = WaveformSource::manual;
    batch->sample_rate_hz = quality.sampling_rate_millihz / 1000.0;
    batch->quality = quality;
    const auto done_now = std::chrono::system_clock::now();
    batch->completed_at = format_utc_time(done_now);
    batch->completed_utc_us = to_utc_microseconds(done_now);
    return std::nullopt;
  });
  if (outcome.report.succeeded()) outcome.batch = std::move(batch);
  return outcome;
}

// 线程安全查询连续波形流当前是否已就绪并正在收流。
bool WaveformStreamBridge::is_streaming() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return streaming_;
}

// 阻塞等待连续波形流就绪，直至进入收流状态、启动失败、服务停止或超时。
std::optional<Error> WaveformStreamBridge::wait_until_streaming(
    std::chrono::steady_clock::time_point deadline, const std::atomic<bool> &stopping) {
  std::unique_lock<std::mutex> lock(mutex_);
  while (!streaming_ && !last_error_ && !stopping.load()) {
    if (cv_.wait_until(lock, deadline) == std::cv_status::timeout) break;
  }
  if (streaming_) return std::nullopt;
  if (stopping.load()) return Error{"service_stopping", "服务正在停止"};
  if (last_error_) return *last_error_;
  return Error{"capture_timeout", "等待波形流就绪超时"};
}

// 持续消费指定路线的 IIO 波形流：自动拼装并回调上报自动批次，同时向等待中的手动任务交接手动批次。
OperationReport WaveformStreamBridge::run(IioDeviceIo &io, const DeviceMapping &mapping, DeviceRole role,
    const std::string &revision, const std::string &device_generation, const std::string &batch_prefix,
    const std::string &expected_identity, const std::atomic<bool> &stopping,
    const std::function<bool()> &keep_running,
    const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_automatic_batch,
    const std::function<void(bool, const std::optional<Error> &)> &on_state_change) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    starting_ = true;
    streaming_ = false;
    last_error_.reset();
    cv_.notify_all();
  }
  OperationReport report;
  run_operation(report, role, OperationKind::batch_capture,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (stopping.load()) return Error{"service_stopping", "服务正在停止"};
    if (role == DeviceRole::feature || !model_supports_role(mapping.model, role))
      return Error{"model_not_supported", "此型号不支持该波形流"};
    if (mapping.feature_path.empty()) return Error{"device_missing", "设备控制节点缺失"};
    const auto &route = waveform_route(role);
    const auto &endpoint = role_path(mapping, role);
    IioSession session(io, mapping, role, operation);
    if (const auto error = session.acquire(expected_identity)) return error;
    const auto buffer_length = read_waveform_stream_buffer_length(io, mapping, role);
    if (!buffer_length) return buffer_length.error;
    const auto initial_clock = read_clock(io, endpoint);
    if (!initial_clock) return initial_clock.error;
    std::vector<std::string> channels;
    for (const auto &field : route.fields) channels.emplace_back(field.name);
    if (const auto error = session.configure(channels, *buffer_length.data, 1)) return error;
    if (!matches_layout(session.layout(), route))
      return Error{route_error_code("invalid", role, "layout"), "扫描字段编码与驱动合约不符"};
    if (const auto error = session.start_stream()) return error;

    const auto initial_status = read_waveform_status(io, endpoint / route.status, role);
    std::uint64_t last_auto_id = initial_status ? initial_status.data->id : 0;

    {
      std::lock_guard<std::mutex> lock(mutex_);
      io_ = &io;
      mapping_ = mapping;
      role_ = role;
      initial_clock_ = *initial_clock.data;
      starting_ = false;
      streaming_ = true;
      cv_.notify_all();
    }
    if (on_state_change) on_state_change(true, std::nullopt);

    struct StreamStateCleanup {
      WaveformStreamBridge &self;
      const std::function<void(bool, const std::optional<Error> &)> &notify;
      ~StreamStateCleanup() {
        std::unique_lock<std::mutex> lock(self.mutex_);
        self.streaming_ = false;
        self.starting_ = false;
        if (self.active_manual_ && !self.active_manual_->finished) {
          self.active_manual_->error = Error{"stream_closed", "波形流在手动采集期间关闭"};
          self.active_manual_->finished = true;
        }
        self.cv_.notify_all();
        self.cv_.wait(lock, [&] { return !self.manual_inflight_; });
        self.io_ = nullptr;
        lock.unlock();
        if (notify) notify(false, std::nullopt);
      }
    } stream_cleanup{*this, on_state_change};

    struct AssemblingBatch {
      std::uint64_t id = 0;
      std::uint32_t source = 0;
      std::shared_ptr<WaveformBatch> batch;
    };
    std::optional<AssemblingBatch> current;
    const std::size_t max_samples = role == DeviceRole::sound ? 4096u : model_max_raw_samples(mapping.model);

    const auto fail_manual_if_waiting = [&](Error err) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (active_manual_ && !active_manual_->finished) {
        active_manual_->error = std::move(err);
        active_manual_->finished = true;
        cv_.notify_all();
      }
    };

    const auto try_finalize_current = [&](std::optional<std::uint64_t> next_record_id) -> std::optional<Error> {
      if (!current) return std::nullopt;
      const auto count = payload_sample_count(current->batch->samples);
      const bool boundary = role == DeviceRole::sound ? (count == 4096u) :
          (count >= 1024u && count <= max_samples && (count & (count - 1)) == 0);
      if (!boundary) {
        if (next_record_id && *next_record_id != current->id) {
          if (current->source == manual_source)
            fail_manual_if_waiting({route_error_code("invalid", role, "samples"), "手动波形批次样本数不完整"});
          current.reset();
        }
        return std::nullopt;
      }
      if (next_record_id && *next_record_id == current->id) return std::nullopt;

      const auto status = lookup_batch_status(io, endpoint, route, current->id, current->source);
      if (!status) {
        if (next_record_id && *next_record_id != current->id) {
          if (current->source == manual_source)
            fail_manual_if_waiting({route_error_code("invalid", role, "quality"), "未找到手动批次对应的完成状态"});
          current.reset();
        }
        return std::nullopt;
      }
      if (count < status->expected_samples) {
        if (next_record_id && *next_record_id != current->id) {
          if (current->source == manual_source)
            fail_manual_if_waiting({route_error_code("invalid", role, "samples"), "手动波形批次提前中断"});
          current.reset();
        }
        return std::nullopt;
      }

      const auto clock = read_clock(io, endpoint);
      if (!clock || *clock.data != initial_clock_)
        return Error{"capture_context_changed", "IIO 时间戳时钟在连续收流期间变化"};

      if (!valid_completed_quality(*status, current->id, current->source, count, role)) {
        if (current->source == manual_source)
          fail_manual_if_waiting({route_error_code("invalid", role, "quality"), "驱动完成状态与本次手动批次不一致"});
        current.reset();
        return std::nullopt;
      }

      if (role == DeviceRole::raw) {
        const auto scales = read_raw_acceleration_scales(io, mapping);
        if (!scales) return scales.error;
        std::get<VibrationSamples>(current->batch->samples).scales = *scales.data;
      }

      current->batch->source_clock = initial_clock_;
      current->batch->sample_rate_hz = status->sampling_rate_millihz / 1000.0;
      current->batch->quality = *status;
      const auto done_now = std::chrono::system_clock::now();
      current->batch->completed_at = format_utc_time(done_now);
      current->batch->completed_utc_us = to_utc_microseconds(done_now);
      current->batch->revision = revision;
      current->batch->device_generation = device_generation;

      if (current->source == automatic_source) {
        if (current->id > last_auto_id) {
          last_auto_id = current->id;
          current->batch->source = WaveformSource::automatic;
          current->batch->id = batch_prefix + "-" + std::to_string(current->id);
          if (on_automatic_batch) on_automatic_batch(current->batch);
        }
      } else {
        current->batch->source = WaveformSource::manual;
        std::lock_guard<std::mutex> lock(mutex_);
        if (active_manual_ && !active_manual_->finished && current->id > active_manual_->previous_id) {
          if (active_manual_->expected_samples && count != active_manual_->expected_samples)
            active_manual_->error = Error{"incomplete_scan_batch", "手动波形记录数与请求不符"};
          else
            active_manual_->batch = current->batch;
          active_manual_->finished = true;
          cv_.notify_all();
        }
      }
      current.reset();
      return std::nullopt;
    };

    const auto should_continue = [&] {
      std::lock_guard<std::mutex> lock(mutex_);
      return keep_running() || manual_inflight_;
    };

    return session.consume_stream(stopping, should_continue,
        [&](const std::vector<ScanRecord> &records, bool idle) -> std::optional<Error> {
      const auto metadata = route.fields.size() - 5;
      for (std::size_t idx = 0; idx < records.size(); ++idx) {
        const auto &record = records[idx];
        const auto *packet = scan_value_at<std::uint64_t>(record, metadata);
        const auto *sample_index = scan_value_at<std::uint64_t>(record, metadata + 1);
        const auto *record_id = scan_value_at<std::uint64_t>(record, metadata + 2);
        const auto *source = scan_value_at<std::uint64_t>(record, metadata + 3);
        const auto *timestamp = scan_value_at<std::int64_t>(record, metadata + 4);
        if (!packet || !sample_index || !record_id || !source || !timestamp)
          return Error{route_error_code("invalid", role, "layout"), "连续流记录缺少预期扫描字段"};
        if (!*record_id || (*source != automatic_source && *source != manual_source))
          return Error{route_error_code("invalid", role, "batch_identity"), "连续流记录批次号或来源编码无效"};

        if (current && *record_id != current->id) {
          if (const auto error = try_finalize_current(*record_id)) return error;
        }

        if (!current) {
          if (*packet != 0 || *sample_index != 0 || *timestamp <= 0) {
            if (*source == manual_source)
              fail_manual_if_waiting({route_error_code("invalid", role, "samples"), "手动波形批次缺少起始包"});
            continue;
          }
          AssemblingBatch next;
          next.id = *record_id;
          next.source = static_cast<std::uint32_t>(*source);
          next.batch = std::make_shared<WaveformBatch>();
          if (role == DeviceRole::raw) next.batch->samples.emplace<VibrationSamples>();
          else next.batch->samples.emplace<SoundSamples>();
          current = std::move(next);
        }

        const auto sample_offset = payload_sample_count(current->batch->samples);
        if (sample_offset >= max_samples) {
          if (current->source == manual_source)
            fail_manual_if_waiting({"extra_samples", "手动波形记录超过上限"});
          current.reset();
          continue;
        }
        std::uint64_t checked_id = current->id;
        if (const auto invalid = append_record(*current->batch, checked_id, sample_offset, route, record, current->source)) {
          if (current->source == manual_source) fail_manual_if_waiting(*invalid);
          current.reset();
          continue;
        }

        std::optional<std::uint64_t> peek_next_id;
        if (idx + 1 < records.size()) {
          if (const auto *next_id = scan_value_at<std::uint64_t>(records[idx + 1], metadata + 2))
            peek_next_id = *next_id;
        }
        if (!peek_next_id || *peek_next_id != current->id) {
          if (const auto error = try_finalize_current(peek_next_id)) return error;
        }
      }
      if (idle && current) {
        if (const auto error = try_finalize_current(std::nullopt)) return error;
      }
      return std::nullopt;
    });
  });

  {
    std::lock_guard<std::mutex> lock(mutex_);
    starting_ = false;
    streaming_ = false;
    last_error_ = report.error;
    cv_.notify_all();
  }
  if (on_state_change && report.error) on_state_change(false, report.error);
  return report;
}

// 在已开启的共享连续流上穿插触发一次手动单批采集，等待收流线程交回批次并完成质量复核。
WaveformCaptureOutcome WaveformStreamBridge::capture_manual(
    const ManualWaveformTicket &ticket, const std::atomic<bool> &stopping) {
  WaveformCaptureOutcome outcome;
  std::shared_ptr<WaveformBatch> completed_batch;

  DeviceRole role = DeviceRole::raw;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    role = role_;
  }

  run_operation(outcome.report, role, OperationKind::batch_capture,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
    IioDeviceIo *io_ptr = nullptr;
    DeviceMapping mapping;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!streaming_ || !io_) return Error{"stream_unavailable", "共享波形流未就绪"};
      if (manual_inflight_ || active_manual_) return Error{"device_busy", "该路线已有在途手动采集"};
      io_ptr = io_;
      mapping = mapping_;
      role = role_;
      manual_inflight_ = true;
    }
    struct ManualGuard {
      WaveformStreamBridge &self;
      ~ManualGuard() {
        std::lock_guard<std::mutex> lock(self.mutex_);
        self.active_manual_ = nullptr;
        self.manual_inflight_ = false;
        self.cv_.notify_all();
      }
    } manual_guard{*this};

    const auto &route = waveform_route(role);
    const auto &endpoint = role_path(mapping, role);
    const auto preparation_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{120};
    if (ticket.on_deadline) ticket.on_deadline(preparation_deadline);

    const auto online = io_ptr->read_text(mapping.feature_path / "sensor_online");
    if (!online) return online.error;
    if (*online.data != "1") return Error{"offline", "设备尚未上线"};
    const auto previous_manual = read_idle_manual_status(*io_ptr, endpoint, route);
    if (!previous_manual) return previous_manual.error;
    const auto before = read_schedule(*io_ptr, mapping, route, true);
    if (!before) return before.error;
    operation.before(*before.data);

    const auto plan = read_waveform_parameters(*io_ptr, mapping, role, ticket.requested_value);
    if (!plan) return plan.error;
    const auto &parameters = *plan.data;
    if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
    if (std::chrono::steady_clock::now() >= preparation_deadline)
      return Error{"capture_timeout", "波形采集准备超时，尚未触发"};

    ManualWaiter waiter;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!streaming_ || !io_) return Error{"stream_closed", "波形流在手动采集触发前已关闭"};
      waiter.previous_id = previous_manual.data->id;
      waiter.expected_samples = parameters.sample_count;
      active_manual_ = &waiter;
    }

    const auto trigger_value = role == DeviceRole::raw ? std::to_string(parameters.sample_count) : std::string("1");
    const auto deadline = std::chrono::steady_clock::now() + ticket.timeout_override.value_or(parameters.timeout);
    if (ticket.on_deadline) ticket.on_deadline(deadline);
    operation.phase(OperationPhase::reading);

    std::optional<Error> waited_error;
    std::shared_ptr<WaveformBatch> waited_batch;
    {
      AsyncDeviceAction writer([&] { return io_ptr->write_text(mapping.feature_path / route.trigger, trigger_value); });
      {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!writer.done() || (!waiter.finished && streaming_ && !stopping.load() &&
               std::chrono::steady_clock::now() <= deadline)) {
          if (writer.done() && writer.error()) break;
          cv_.wait_for(lock, std::chrono::milliseconds{25});
          if (writer.done() && (!streaming_ || stopping.load() || std::chrono::steady_clock::now() > deadline)) break;
        }
        // 在仍持有锁时摘除观察指针并转移结果，消除超时或提前返回后流线程并发写入的数据竞争。
        active_manual_ = nullptr;
        waited_error = std::move(waiter.error);
        waited_batch = std::move(waiter.batch);
      }
      if (writer.error()) {
        if (role == DeviceRole::raw && writer.error()->system_errno == EOPNOTSUPP)
          return Error{"raw_capture_not_supported", "驱动拒绝振动采集，请核对当前采样率、波特率及串口格式", EOPNOTSUPP};
        return *writer.error();
      }
    }

    if (stopping.load()) return Error{"service_stopping", "服务停止，等待在途采集收尾"};
    if (waited_error) return *waited_error;
    if (!waited_batch) return Error{"capture_timeout", "共享流手动波形采集超时"};

    operation.phase(OperationPhase::validating);
    const auto after = read_schedule(*io_ptr, mapping, route, true);
    if (!after) return after.error;
    operation.after(*after.data);
    if (after.data->state.config_version != before.data->state.config_version ||
        after.data->state.requested_mode != before.data->state.requested_mode)
      return Error{"capture_context_changed", "任务期间驱动配置发生变化"};

    const auto completed = read_waveform_status(*io_ptr, endpoint / route.manual_status, role);
    if (!completed) return completed.error;
    if (!complete_batch(*completed.data, waited_batch->quality.id, previous_manual.data->id, parameters))
      return Error{route_error_code("invalid", role, "quality"), "驱动完成状态与本次完整批次不一致"};
    if (const auto error = verify_waveform_parameters(*io_ptr, mapping, role, parameters, *completed.data))
      return error;

    waited_batch->id = ticket.operation_id + "-" + device_role_name(role);
    waited_batch->operation_id = ticket.operation_id;
    waited_batch->revision = ticket.revision;
    waited_batch->device_generation = ticket.device_generation;
    waited_batch->source = WaveformSource::manual;
    waited_batch->quality = *completed.data;
    completed_batch = std::move(waited_batch);
    return std::nullopt;
  });

  if (outcome.report.succeeded()) outcome.batch = std::move(completed_batch);
  return outcome;
}

} // namespace edgesense
