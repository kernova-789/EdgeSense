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

// 状态按键名取值，历史记录按表头顺序取值。两种格式共用同一组批次字段和校验。
template <typename ReadNumber>
bool parse_batch_fields(WaveformStatus &status, ReadNumber number) {
  return number("id", status.id) && number("source", status.source) &&
      status.source <= manual_source && (status.id == 0) == (status.source == 0) &&
      number("expected_samples", status.expected_samples) &&
      number("published_samples", status.published_samples) && status.published_samples <= status.expected_samples &&
      number("sampling_rate_millihz", status.sampling_rate_millihz) &&
      number("packets", status.packets) && number("sequence_gaps", status.sequence_gaps) &&
      number("crc_errors", status.crc_errors) && number("frame_errors", status.frame_errors) &&
      number("ignored_bytes", status.ignored_bytes) && number("elapsed_ms", status.elapsed_ms) &&
      number("error", status.error) && status.error <= 0;
}

// 从 sysfs 读取波形状态节点并解析为 WaveformStatus。
Result<WaveformStatus> read_waveform_status(IioDeviceIo &io, const std::filesystem::path &path, DeviceRole role) {
  const auto text = io.read_text(path);
  if (!text) return failure<WaveformStatus>(*text.error);
  return parse_waveform_status(*text.data, role);
}

// 读取手动采集状态，并确认它当前处于空闲状态（无在途手动任务）。
Result<WaveformStatus> read_idle_manual_status(IioDeviceIo &io, const std::filesystem::path &endpoint,
    const WaveformRoute &route) {
  const auto status = read_waveform_status(io, endpoint / route.manual_status, route.role);
  if (status && status.data->active_id)
    return failure<WaveformStatus>("device_busy", "已有同路线手动任务");
  return status;
}

bool mode_selected(const AcquisitionState &state, const char *mode) {
  return state.requested_mode == mode || state.applied_mode == mode;
}

// 检查手动波形采集是否与同路线自动采集冲突（未接管共享流时拒绝），并复核公共调度状态。
std::optional<Error> manual_schedule_error(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled, bool stream_owned) {
  if (!stream_owned) {
    if (!mode_selected(state, device_role_name(role)) && mode_selected(state, "alternating")) {
      if (state.config_pending())
        return Error{"driver_configuration_pending", "交替路线配置尚未生效，暂不能确认波形流归属"};
      if (!alternating_enabled || (*alternating_enabled != "0" && *alternating_enabled != "1"))
        return Error{"invalid_acquisition_status", "无法确认交替模式的路线开关"};
    }
    if (schedule_selects_waveform_automatic(state, role, alternating_enabled))
      return Error{route_error_code("automatic", role, "active"), "同路线自动采集与手动采集共享波形流"};
  }
  if (state.idle_reason == "firmware_blocked" || state.idle_reason == "control_busy")
    return Error{"device_busy", "驱动正在执行固件或独占控制事务"};
  if (state.connection != "ready" || state.applied_mode == "none")
    return Error{"device_not_ready", "驱动尚未完成连接和配置"};
  return std::nullopt;
}

// 读取并校验驱动调度状态快照（交替模式下同步读取并复核路线开关），确认允许手动采集。
Result<AcquisitionSnapshot> read_schedule(IioDeviceIo &io, const DeviceMapping &mapping,
    const WaveformRoute &route, bool stream_owned = false) {
  const auto path = mapping.feature_path / "sensor_acquisition_status";
  auto snapshot = decode_acquisition_snapshot(io.read_text(path));
  if (!snapshot) return snapshot;
  std::optional<std::string> alternating;
  const auto &state = snapshot.data->state;
  if (!stream_owned && mode_selected(state, "alternating")) {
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

std::optional<Error> check_schedule_change(const AcquisitionSnapshot &before, const AcquisitionSnapshot &after) {
  if (after.state.config_version != before.state.config_version || after.state.requested_mode != before.state.requested_mode)
    return Error{"capture_context_changed", "任务期间驱动配置发生变化"};
  return std::nullopt;
}

auto notify_deadline(std::chrono::milliseconds timeout, const CaptureDeadlineObserver &notify) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  if (notify) notify(deadline);
  return deadline;
}

std::optional<Error> preparation_error(const std::atomic<bool> &stopping,
                                       std::chrono::steady_clock::time_point deadline) {
  if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
  if (std::chrono::steady_clock::now() >= deadline)
    return Error{"capture_timeout", "波形采集准备超时，尚未触发"};
  return std::nullopt;
}

std::string trigger_value(DeviceRole role, std::size_t sample_count) {
  return role == DeviceRole::raw ? std::to_string(sample_count) : "1";
}

Error capture_error(DeviceRole role, const Error &error) {
  if (role == DeviceRole::raw && error.system_errno == EOPNOTSUPP)
    return {"raw_capture_not_supported", "驱动拒绝振动采集，请核对当前采样率、波特率及串口格式", EOPNOTSUPP};
  return error;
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

std::optional<Error> configure_waveform(IioSession &session, const WaveformRoute &route, std::size_t length) {
  std::vector<std::string> channels;
  for (const auto &field : route.fields) channels.emplace_back(field.name);
  if (auto error = session.configure(channels, length, 1)) return error;
  if (!matches_layout(session.layout(), route))
    return Error{route_error_code("invalid", route.role, "layout"), "扫描字段编码与驱动合约不符"};
  return std::nullopt;
}

std::shared_ptr<WaveformBatch> new_batch(DeviceRole role, std::uint32_t source, std::size_t reserve = 0) {
  auto batch = std::make_shared<WaveformBatch>();
  batch->quality.source = source;
  if (role == DeviceRole::sound) batch->samples.emplace<SoundSamples>().reserve(reserve);
  else batch->samples.emplace<VibrationSamples>().counts.reserve(reserve);
  return batch;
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

// 两种采集路径都只取一次扫描记录末尾的五个字段，不改变 IIO 解码布局。
struct SampleMetadata {
  std::uint64_t packet, index, batch_id, source;
  std::int64_t timestamp;
};

std::optional<SampleMetadata> sample_metadata(const ScanRecord &record, std::size_t offset) {
  const auto *packet = scan_value_at<std::uint64_t>(record, offset);
  const auto *index = scan_value_at<std::uint64_t>(record, offset + 1);
  const auto *id = scan_value_at<std::uint64_t>(record, offset + 2);
  const auto *source = scan_value_at<std::uint64_t>(record, offset + 3);
  const auto *timestamp = scan_value_at<std::int64_t>(record, offset + 4);
  if (!packet || !index || !id || !source || !timestamp) return std::nullopt;
  return SampleMetadata{*packet, *index, *id, *source, *timestamp};
}

// 组批期间只填写 quality 的批号与来源。验收通过后用驱动完成记录整体替换。
std::optional<Error> append_record(WaveformBatch &batch, DeviceRole role, const ScanRecord &record,
    const SampleMetadata &sample, std::size_t offset) {
  if (!sample.batch_id || sample.source != batch.quality.source ||
      (offset && sample.batch_id != batch.quality.id))
    return Error{route_error_code("invalid", role, "batch_identity"), "波形记录混入另一批次或其他来源"};
  if (sample.packet != offset / waveform_samples_per_packet || sample.index != offset % waveform_samples_per_packet ||
      sample.timestamp <= 0 || sample.timestamp < batch.last_iio_timestamp_ns || !append_payload(batch.samples, record))
    return Error{route_error_code("invalid", role, "samples"), "波形包序、样本或 IIO 时间戳校验失败"};
  if (!offset) {
    batch.quality.id = sample.batch_id;
    batch.first_iio_timestamp_ns = sample.timestamp;
  }
  batch.last_iio_timestamp_ns = sample.timestamp;
  return std::nullopt;
}

// 手动和连续流共用批次身份、点数、包数和质量计数校验。
bool valid_completed_quality(const WaveformStatus &status, std::uint64_t batch_id, std::uint32_t source,
    std::size_t sample_count) {
  return status.id == batch_id && status.source == source &&
      status.expected_samples == sample_count && status.published_samples == sample_count &&
      status.packets == sample_count / waveform_samples_per_packet &&
      !status.sequence_gaps && !status.crc_errors && !status.ignored_bytes && !status.frame_errors && !status.error;
}

// 独占采集和共享流都以触发后的手动状态为最终验收依据。
std::optional<Error> complete_manual(IioDeviceIo &io, const DeviceMapping &mapping, const DeviceOperation &task,
    const WaveformRoute &route, WaveformBatch &batch, std::uint64_t previous_id, const WaveformParameters &parameters) {
  const auto role = route.role;
  const auto completed = read_waveform_status(io, role_path(mapping, role) / route.manual_status, role);
  if (!completed) return completed.error;
  const auto &status = *completed.data;
  if (status.active_id || status.id <= previous_id ||
      !valid_completed_quality(status, batch.quality.id, manual_source, parameters.sample_count))
    return Error{route_error_code("invalid", role, "quality"), "驱动完成状态与本次完整批次不一致"};
  if (auto error = verify_waveform_parameters(io, mapping, role, parameters, status)) return error;

  batch.quality = status;
  batch.id = task.id + "-" + device_role_name(role);
  batch.operation_id = task.id;
  batch.revision = task.request.expected_revision;
  batch.device_generation = task.request.expected_device_generation;
  return std::nullopt;
}

void stamp_completion(WaveformBatch &batch, const std::string &clock) {
  batch.source_clock = clock;
  const auto now = std::chrono::system_clock::now();
  batch.completed_at = format_utc_time(now);
  batch.completed_utc_us = to_utc_microseconds(now);
}

// 每轮优先查历史，再核对路线状态。只有驱动尚在发布本批时才继续等待。
std::optional<WaveformStatus> lookup_batch_status(IioDeviceIo &io, const std::filesystem::path &endpoint,
    const WaveformRoute &route, std::uint64_t batch_id, std::uint32_t source) {
  for (unsigned attempt = 0; attempt < 4; ++attempt) {
    if (const auto text = io.read_text(endpoint / route.history)) {
      if (const auto history = parse_waveform_history(*text.data, route.role)) {
        for (const auto &entry : history.data->entries)
          if (entry.result.id == batch_id) return entry.result;
      }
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

// 一个收流会话只保留一个未结束的批次。读到下一批才可判定缺包，空闲时仍可补齐完成状态。
// 单批损坏只丢弃该批，手动批次还要唤醒等待方。布局、时钟或量程失效才中止整个流。
struct BatchAssembler {
  IioDeviceIo &io;
  const DeviceMapping &mapping;
  const WaveformRoute &route;
  const std::string &clock;
  std::function<void(std::shared_ptr<WaveformBatch>)> automatic;
  std::function<void(std::shared_ptr<WaveformBatch>, std::optional<Error>)> manual;

  const DeviceRole role = route.role;
  const std::size_t limit = role == DeviceRole::sound ? 4096u : model_max_raw_samples(mapping.model);
  std::shared_ptr<WaveformBatch> current{};

  void discard(Error error) {
    if (current->quality.source == manual_source) manual(nullptr, std::move(error));
    current.reset();
  }

  std::optional<Error> finish(bool next_batch) {
    const auto count = payload_sample_count(current->samples);
    const auto id = current->quality.id;
    const auto source = current->quality.source;
    if (role == DeviceRole::sound ? count != limit : !raw_sample_count_valid(count)) {
      if (next_batch) discard({route_error_code("invalid", role, "samples"), "手动波形批次样本数不完整"});
      return std::nullopt;
    }

    // 1024 点也可能是更长振动批次的前半段，必须对照驱动声明的长度。
    const auto &endpoint = role_path(mapping, role);
    const auto status = lookup_batch_status(io, endpoint, route, id, source);
    if (!status) {
      if (next_batch) discard({route_error_code("invalid", role, "quality"), "未找到手动批次对应的完成状态"});
      return std::nullopt;
    }
    if (count < status->expected_samples) {
      if (next_batch) discard({route_error_code("invalid", role, "samples"), "手动波形批次提前中断"});
      return std::nullopt;
    }

    const auto current_clock = read_clock(io, endpoint);
    if (!current_clock || *current_clock.data != clock)
      return Error{"capture_context_changed", "IIO 时间戳时钟在连续收流期间变化"};
    if (!valid_completed_quality(*status, id, source, count) ||
        !valid_waveform_sampling_rate_millihz(role, status->sampling_rate_millihz)) {
      discard({route_error_code("invalid", role, "quality"), "驱动完成状态与本次手动批次不一致"});
      return std::nullopt;
    }
    if (role == DeviceRole::raw) {
      const auto scales = read_raw_acceleration_scales(io, mapping);
      if (!scales) return scales.error;
      std::get<VibrationSamples>(current->samples).scales = *scales.data;
    }
    current->quality = *status;
    stamp_completion(*current, clock);
    if (source == automatic_source) automatic(std::move(current));
    else manual(std::move(current), std::nullopt);
    return std::nullopt;
  }

  std::optional<Error> consume(const std::vector<ScanRecord> &records) {
    const auto metadata = route.fields.size() - 5;
    for (const auto &record : records) {
      const auto sample = sample_metadata(record, metadata);
      // 即使新记录的其他字段损坏，也先按批号交付上一批。
      const auto *id = sample ? &sample->batch_id : scan_value_at<std::uint64_t>(record, metadata + 2);
      if (current && (!id || *id != current->quality.id)) {
        if (auto error = finish(id != nullptr)) return error;
      }
      if (!sample) return Error{route_error_code("invalid", role, "layout"), "连续流记录缺少预期扫描字段"};
      if (!sample->batch_id || (sample->source != automatic_source && sample->source != manual_source))
        return Error{route_error_code("invalid", role, "batch_identity"), "连续流记录批次号或来源编码无效"};
      if (!current) {
        if (sample->packet || sample->index || sample->timestamp <= 0) {
          if (sample->source == manual_source)
            manual(nullptr, Error{route_error_code("invalid", role, "samples"), "手动波形批次缺少起始包"});
          continue;
        }
        current = new_batch(role, static_cast<std::uint32_t>(sample->source));
      }

      const auto offset = payload_sample_count(current->samples);
      if (offset >= limit) {
        discard({"extra_samples", "手动波形记录超过上限"});
        continue;
      }
      if (auto error = append_record(*current, role, record, *sample, offset)) discard(std::move(*error));
    }
    // 空读也重查一次完成状态。未收齐的批次保留到下一轮。
    return current ? finish(false) : std::nullopt;
  }
};

} // namespace

// 解析单行 key=value 波形状态文本（*_capture_status），并校验各字段取值不变量。
Result<WaveformStatus> parse_waveform_status(const std::string &text, DeviceRole role) {
  WaveformStatus status;
  const auto parsed_fields = parse_status_fields(text);
  if (!parsed_fields)
    return failure<WaveformStatus>(route_error_code("invalid", role, "status"), "驱动波形字段缺失、重复或格式无效");
  const auto number = [&](const char *key, auto &value) {
    const auto field = parsed_fields->find(key);
    return field != parsed_fields->end() && parse_token_number(field->second, value);
  };
  if (!number("active_id", status.active_id) || !parse_batch_fields(status, number))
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
  const auto first = history.first_sequence;
  const auto last = history.last_sequence;
  if ((first == 0) != (last == 0) || last < first || last - first >= 16) return invalid_history();

  std::string row;
  const auto expected_rows = first == 0 ? 0 : last - first + 1;
  while (std::getline(lines, row)) {
    if (row.empty()) continue;
    if (history.entries.size() >= expected_rows) return invalid_history();
    std::istringstream tokens(row);
    std::string token;
    const auto number = [&](const char *, auto &value) {
      return (tokens >> token) && parse_token_number(token, value);
    };
    WaveformHistoryEntry entry;
    if (!number("seq", entry.sequence) || entry.sequence != first + history.entries.size() ||
        !parse_batch_fields(entry.result, number) || entry.result.id == 0 || (tokens >> token))
      return invalid_history();
    history.entries.push_back(entry);
  }
  if (history.entries.size() != expected_rows) return invalid_history();
  return {std::move(history), std::nullopt};
}

// 周期观察并解析指定波形路线的综合状态、手动状态与历史表，写入目标观测结果。
void observe_waveform_telemetry(AttributeReader &reader, DeviceRole role, WaveformObservation &target) {
  const auto &route = waveform_route(role);
  const auto observe = [&](const char *name, auto parse, auto &destination) {
    const auto text = reader.read(role, name);
    if (!text) return;
    auto parsed = parse(*text.data, role);
    if (!parsed) reader.record_validation_error(attribute_key(role, name), *parsed.error);
    destination = std::move(parsed.data);
  };
  target.status.reset();
  observe(route.status, parse_waveform_status, target.status);
  observe(route.manual_status, parse_waveform_status, target.manual_status);
  observe(route.history, parse_waveform_history, target.history);
}

// 判断当前驱动调度模式（含交替模式开关）是否选中了该路线的自动波形采集。
bool schedule_selects_waveform_automatic(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled) {
  if (role == DeviceRole::feature) return false;
  return mode_selected(state, device_role_name(role)) ||
      (mode_selected(state, "alternating") && alternating_enabled && *alternating_enabled == "1");
}

// 依据内存观测快照检查手动波形采集前置条件（在线、状态、Buffer 占用与调度冲突）。
std::optional<Error> waveform_capture_precondition(const DeviceObservation &device, DeviceRole role,
    bool in_progress, bool stream_owned) {
  if (const auto error = check_waveform_online(device.online, device.waveform(role).status, role,
                                                in_progress, stream_owned))
    return error;
  const auto buffer = attribute_text(device.properties, attribute_key(role, "buffer/enable"));
  if (!buffer) return Error{"buffer_state_unknown", "无法确认波形 Buffer 状态"};
  if (*buffer != "0" && !((in_progress || stream_owned) && *buffer == "1"))
    return Error{"external_buffer_active", "波形 Buffer 已有消费者"};
  if (auto error = device.acquisition_error()) return error;
  return manual_schedule_error(device.acquisition->state, role,
      attribute_text(device.properties, attribute_key(DeviceRole::feature, waveform_route(role).alternating_enable)), stream_owned);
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
    const auto preparation_deadline = notify_deadline(std::chrono::seconds{120}, on_deadline);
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
    if (auto error = preparation_error(stopping, preparation_deadline)) return error;
    if (auto error = configure_waveform(session, route, parameters.buffer_length)) return error;

    const auto confirm_schedule = [&](bool finished) -> std::optional<Error> {
      const auto current = read_schedule(io, mapping, route);
      if (!current) return current.error;
      if (finished) operation.after(*current.data);
      return check_schedule_change(*before.data, *current.data);
    };
    if (const auto error = session.start_stream([&] { return confirm_schedule(false); })) return error;
    if (const auto error = confirm_schedule(false)) return error;
    const auto previous = read_idle_manual_status(io, endpoint, route);
    if (!previous) return previous.error;
    if (auto error = preparation_error(stopping, preparation_deadline)) return error;

    batch = new_batch(role, manual_source, parameters.sample_count);
    if (parameters.acceleration_scales)
      std::get<VibrationSamples>(batch->samples).scales = *parameters.acceleration_scales;
    const auto value = trigger_value(role, parameters.sample_count);
    const auto deadline = notify_deadline(timeout_override.value_or(parameters.timeout), on_deadline);
    operation.phase(OperationPhase::reading);
    if (const auto error = session.capture_with_blocking_trigger(parameters.sample_count, stopping, deadline,
        [&] { return io.write_text(mapping.feature_path / route.trigger, value); },
        [&](const ScanRecord &record) -> std::optional<Error> {
          const auto sample = sample_metadata(record, route.fields.size() - 5);
          if (!sample) return Error{route_error_code("invalid", role, "layout"), "记录缺少预期类型的扫描字段"};
          return append_record(*batch, role, record, *sample, payload_sample_count(batch->samples));
        })) {
      return capture_error(role, *error);
    }

    if (const auto error = confirm_schedule(true)) return error;
    const auto final_clock = read_clock(io, endpoint);
    if (!final_clock || final_clock.data != initial_clock.data)
      return Error{"capture_context_changed", "IIO 时间戳时钟发生变化"};
    if (auto error = complete_manual(io, mapping, task, route, *batch,
        std::max(previous.data->id, status.data->id), parameters)) return error;
    if (auto error = confirm_schedule(false)) return error;
    stamp_completion(*batch, *initial_clock.data);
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
    if (auto error = configure_waveform(session, route, *buffer_length.data)) return error;
    if (const auto error = session.start_stream()) return error;

    const auto initial_status = read_waveform_status(io, endpoint / route.status, role);
    std::uint64_t last_auto_id = initial_status ? initial_status.data->id : 0;

    const auto publish = [&](std::shared_ptr<WaveformBatch> batch) {
      if (batch->quality.id <= last_auto_id) return;
      last_auto_id = batch->quality.id;
      batch->id = batch_prefix + "-" + std::to_string(last_auto_id);
      batch->revision = revision;
      batch->device_generation = device_generation;
      if (on_automatic_batch) on_automatic_batch(std::move(batch));
    };
    const auto handoff = [&](std::shared_ptr<WaveformBatch> batch, std::optional<Error> error) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!active_manual_ || active_manual_->finished) return;
      auto &waiter = *active_manual_;
      if (batch && batch->quality.id <= waiter.previous_id) return;
      if (batch && waiter.expected_samples && payload_sample_count(batch->samples) != waiter.expected_samples)
        error = Error{"incomplete_scan_batch", "手动波形记录数与请求不符"};
      if (error) waiter.error = std::move(error);
      else waiter.batch = std::move(batch);
      waiter.finished = true;
      cv_.notify_all();
    };

    BatchAssembler assembler{io, mapping, route, *initial_clock.data, publish, handoff};
    const auto should_continue = [&] {
      std::lock_guard<std::mutex> lock(mutex_);
      return keep_running() || manual_inflight_;
    };

    // 先撤销借用关系再关闭 IIO 会话。状态回调可能抛异常，必须在析构函数外调用。
    struct StreamStateCleanup {
      WaveformStreamBridge &self;
      ~StreamStateCleanup() {
        std::unique_lock<std::mutex> lock(self.mutex_);
        self.streaming_ = false;
        if (self.active_manual_ && !self.active_manual_->finished) {
          self.active_manual_->error = Error{"stream_closed", "波形流在手动采集期间关闭"};
          self.active_manual_->finished = true;
        }
        self.cv_.notify_all();
        self.cv_.wait(lock, [&] { return !self.manual_inflight_; });
        self.io_ = nullptr;
      }
    };
    std::optional<Error> result;
    {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        mapping_ = mapping;
        io_ = &io;
        role_ = role;
        streaming_ = true;
        cv_.notify_all();
      }
      StreamStateCleanup cleanup{*this};
      if (on_state_change) on_state_change(true, std::nullopt);
      result = session.consume_stream(stopping, should_continue,
          [&](const auto &records, bool) { return assembler.consume(records); });
    }
    if (on_state_change) on_state_change(false, std::nullopt);
    return result;
  });

  {
    std::lock_guard<std::mutex> lock(mutex_);
    streaming_ = false;
    last_error_ = report.error;
    cv_.notify_all();
  }
  if (on_state_change && report.error) on_state_change(false, report.error);
  return report;
}

// 在已开启的共享连续流上穿插触发一次手动单批采集，等待收流线程交回批次并完成质量复核。
WaveformCaptureOutcome WaveformStreamBridge::capture_manual(
    const DeviceOperation &task, const std::atomic<bool> &stopping,
    const CaptureDeadlineObserver &on_deadline, std::optional<std::chrono::milliseconds> timeout_override) {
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
    // 先创建等待对象，确保异常退出时 ManualGuard 会在对象析构前解除注册。
    ManualWaiter waiter;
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

    auto &io = *io_ptr;
    const auto &route = waveform_route(role);
    const auto &endpoint = role_path(mapping, role);
    const auto preparation_deadline = notify_deadline(std::chrono::seconds{120}, on_deadline);

    const auto online = io.read_text(mapping.feature_path / "sensor_online");
    if (!online) return online.error;
    if (*online.data != "1") return Error{"offline", "设备尚未上线"};
    const auto previous_manual = read_idle_manual_status(io, endpoint, route);
    if (!previous_manual) return previous_manual.error;
    const auto before = read_schedule(io, mapping, route, true);
    if (!before) return before.error;
    operation.before(*before.data);

    const auto plan = read_waveform_parameters(io, mapping, role, task.request.requested_value);
    if (!plan) return plan.error;
    const auto &parameters = *plan.data;
    if (auto error = preparation_error(stopping, preparation_deadline)) return error;

    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!streaming_ || !io_) return Error{"stream_closed", "波形流在手动采集触发前已关闭"};
      waiter.previous_id = previous_manual.data->id;
      waiter.expected_samples = parameters.sample_count;
      active_manual_ = &waiter;
    }

    const auto value = trigger_value(role, parameters.sample_count);
    const auto deadline = notify_deadline(timeout_override.value_or(parameters.timeout), on_deadline);
    operation.phase(OperationPhase::reading);

    {
      AsyncDeviceAction writer([&] { return io.write_text(mapping.feature_path / route.trigger, value); });
      std::unique_lock<std::mutex> lock(mutex_);
      // 停止或超时也要等触发写入返回，期间不能释放借用的 I/O。
      while (!writer.done() || (!waiter.finished && streaming_ && !stopping.load() &&
             std::chrono::steady_clock::now() <= deadline)) {
        if (writer.done() && writer.error()) break;
        cv_.wait_for(lock, std::chrono::milliseconds{25});
      }
      // 摘除后只有本线程可以访问 waiter。
      active_manual_ = nullptr;
      lock.unlock();
      if (writer.error()) return capture_error(role, *writer.error());
    }

    if (stopping.load()) return Error{"service_stopping", "服务停止，等待在途采集收尾"};
    if (waiter.error) return waiter.error;
    if (!waiter.batch) return Error{"capture_timeout", "共享流手动波形采集超时"};

    operation.phase(OperationPhase::validating);
    const auto after = read_schedule(io, mapping, route, true);
    if (!after) return after.error;
    operation.after(*after.data);
    if (const auto error = check_schedule_change(*before.data, *after.data)) return error;

    if (auto error = complete_manual(io, mapping, task, route, *waiter.batch, waiter.previous_id, parameters)) return error;
    completed_batch = std::move(waiter.batch);
    return std::nullopt;
  });

  if (outcome.report.succeeded()) outcome.batch = std::move(completed_batch);
  return outcome;
}

} // namespace edgesense
