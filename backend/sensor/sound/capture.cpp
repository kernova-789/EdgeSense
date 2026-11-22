#include "common/time.hpp"
#include "sensor/sound/capture.hpp"
#include "sensor/sound/state.hpp"
#include "sensor/models/attributes.hpp"
#include "sensor/sound/stream.hpp"
#include "sensor/iio/acquisition_state.hpp"
#include "sensor/iio/session.hpp"
#include "common/text.hpp"
#include <algorithm>
#include <cerrno>
namespace edgesense {
namespace {
namespace fs = std::filesystem;
using Contract = SoundHardwareContract;

Result<SoundStatus> read_sound_status(SysfsIo &attributes, const fs::path &sound) {
  const auto text = attributes.read_text(sound / "sound_capture_status");
  if (!text) return failure<SoundStatus>(*text.error);
  return parse_sound_status(*text.data);
}

Result<AcquisitionSnapshot> read_sound_schedule(SysfsIo &attributes, const DeviceMapping &mapping) {
  const auto snapshot = read_acquisition_snapshot(attributes, mapping);
  if (!snapshot) return snapshot;
  const auto &state = snapshot.data->state;
  std::optional<std::string> alternating_sound; // 交替声音开关的实际读回 "0"/"1"；不涉及交替模式或读取失败时可能为 nullopt。
  if (state.requested_mode == "alternating" || state.applied_mode == "alternating") {
    alternating_sound = attributes.read_text(mapping.feature_path / "sensor_alternating_sound_en").data;
    const auto confirmed = read_acquisition_snapshot(attributes, mapping);
    if (!confirmed || confirmed.data->state.config_version != state.config_version ||
        confirmed.data->state.applied_config_version != state.applied_config_version)
      return failure<AcquisitionSnapshot>("capture_context_changed", "读取声音路线开关期间调度配置变化");
  }
  if (const auto error = manual_sound_schedule_error(state, alternating_sound))
    return failure<AcquisitionSnapshot>(*error);
  return snapshot;
}

class SoundCaptureSession {
public:
  SoundCaptureSession(SysfsIo &attributes, IioStream &stream, DeviceAccess &access,
      const DeviceMapping &mapping, OperationContext &operation)
      : attributes_(attributes), stream_(stream), mapping_(mapping), operation_(operation),
        resources_(attributes, stream, access, mapping, DeviceRole::sound, operation) {}

  std::optional<Error> acquire(const std::atomic<bool> &stopping) {
    if (stopping.load()) return Error{"service_stopping", "服务停止，未触发声音采集"};
    if (!model_supports_role(mapping_.model, DeviceRole::sound)) return Error{"model_not_supported", "此型号不支持声音采集"};
    if (mapping_.feature_path.empty()) return Error{"device_missing", "设备控制节点缺失"};
    if (const auto error = resources_.acquire()) return error;
    const auto online = attributes_.read_text(mapping_.feature_path / "sensor_online");
    if (!online) return online.error;
    if (*online.data != "1") return Error{"device_offline", "设备未在线"};
    const auto status = read_sound_status(attributes_, mapping_.sound_path);
    if (!status) return status.error;
    if (status.data->active) return Error{"device_busy", "驱动已有声音动作"};
    captures_before_ = status.data->captures;
    const auto schedule = read_sound_schedule(attributes_, mapping_);
    if (!schedule) return schedule.error;
    initial_config_version_ = schedule.data->state.config_version;
    initial_mode_ = schedule.data->state.requested_mode;
    operation_.before(*schedule.data);
    return std::nullopt;
  }
  std::optional<Error> configure() {
    const auto channels = attributes_.scan_channels(mapping_.sound_path);
    if (!channels) return channels.error;
    if (channels.data->size() != Contract::channels.size() ||
        !std::all_of(Contract::channels.begin(), Contract::channels.end(), [&](const char *name) {
          return std::count(channels.data->begin(), channels.data->end(), name) == 1;
        }))
      return Error{"invalid_sound_layout", "声音扫描通道与当前支持布局不符"};
    if (const auto error = resources_.verify_identity()) return error;
    resources_.claim_buffer(); // 从首次配置写开始，所有退出路径均需确认基准停流态。
    for (const auto *channel : Contract::channels)
      if (const auto error = attributes_.write_text(mapping_.sound_path / "scan_elements" / (std::string(channel) + "_en"), "1"))
        return error;
    if (const auto error = attributes_.write_text(mapping_.sound_path / "buffer/length", std::to_string(Contract::buffer_length)))
      return error;
    if (const auto error = attributes_.write_text(mapping_.sound_path / "buffer/watermark", std::to_string(Contract::buffer_watermark)))
      return error;
    const auto layout = read_layout();
    if (!layout) return layout.error;
    layout_ = *layout.data;
    layout_description_ = describe_scan_layout(layout_);
    if (const auto error = verify_parameters()) return error;
    const auto clock = read_clock();
    if (!clock) return clock.error;
    source_clock_ = *clock.data;
    for (const auto &setting : std::array<std::pair<const char *, std::size_t>, 2>{{
        {"buffer/length", Contract::buffer_length}, {"buffer/watermark", Contract::buffer_watermark}}}) {
      const auto value = attributes_.read_text(mapping_.sound_path / setting.first);
      if (!value) return value.error;
      if (*value.data != std::to_string(setting.second))
        return Error{"configuration_unconfirmed", "声音缓冲容量或水位读回不一致"};
    }
    return std::nullopt;
  }


  std::optional<Error> start(const std::atomic<bool> &stopping) {
    if (const auto error = resources_.open_stream()) return error;
    if (const auto error = confirm_schedule(false)) return error;
    if (const auto error = resources_.enable_buffer()) return error;
    const auto previous = stream_.read_stream(layout_.record_size_bytes * Contract::buffer_length);
    if (!previous) return previous.error;
    if (!previous.data->empty()) return Error{"stale_iio_data", "声音 Buffer 含未知旧数据"};
    if (const auto error = confirm_schedule(false)) return error;
    if (stopping.load()) return Error{"service_stopping", "服务停止，未触发声音采集"};
    return resources_.verify_identity();
  }

  Result<SoundStatus> verify_completed_batch() {
    if (const auto error = resources_.verify_identity()) return failure<SoundStatus>(*error);
    const auto layout = read_layout();
    if (!layout || describe_scan_layout(*layout.data) != layout_description_)
      return failure<SoundStatus>("capture_context_changed", "声音扫描布局发生变化");
    const auto enabled = attributes_.read_text(mapping_.sound_path / "buffer/enable");
    if (!enabled) return failure<SoundStatus>(*enabled.error);
    if (*enabled.data != "1") return failure<SoundStatus>("capture_context_changed", "声音 Buffer 被关闭");
    if (const auto error = verify_parameters()) return failure<SoundStatus>(*error);
    if (const auto error = confirm_schedule(true)) return failure<SoundStatus>(*error);
    const auto clock = read_clock();
    if (!clock || *clock.data != source_clock_)
      return failure<SoundStatus>("capture_context_changed", "声音源时间戳时钟发生变化");
    const auto status = read_sound_status(attributes_, mapping_.sound_path);
    if (!status) return status;
    const auto &after = *status.data;
    if (after.active || after.packets != Contract::packet_count || after.sequence_gaps || after.crc_errors ||
        after.ignored_bytes || after.buffer_drops || after.error ||
        after.captures != static_cast<std::uint32_t>(captures_before_ + std::uint32_t{1}))
      return failure<SoundStatus>("invalid_sound_quality", "声音最终状态或完成计数未通过校验");
    return status;
  }
  const ScanLayout &layout() const { return layout_; }
  // 返回本会话保存的时钟名，如 "realtime"；节点不存在时为 "unknown"，不是时间值。
  const std::string &source_clock() const { return source_clock_; }
private:
  std::optional<Error> confirm_schedule(bool record_final_state) {
    const auto snapshot = read_sound_schedule(attributes_, mapping_);
    if (!snapshot) return snapshot.error;
    if (record_final_state) operation_.after(*snapshot.data);
    if (snapshot.data->state.config_version != initial_config_version_ ||
        snapshot.data->state.requested_mode != initial_mode_)
      return Error{"capture_context_changed", "声音任务期间驱动配置发生变化"};
    return std::nullopt;
  }
  Result<ScanLayout> read_layout() {
    std::vector<ScanFieldSpec> fields;
    for (const auto *channel : Contract::channels) {
      const auto base = mapping_.sound_path / "scan_elements" / channel;
      const auto enabled = attributes_.read_text(base.string() + "_en");
      if (!enabled) return failure<ScanLayout>(*enabled.error);
      if (*enabled.data != "1")
        return failure<ScanLayout>("configuration_unconfirmed", "声音扫描通道未确认启用");
      const auto index_text = attributes_.read_text(base.string() + "_index");
      if (!index_text) return failure<ScanLayout>(*index_text.error);
      const auto index = parse_integer(*index_text.data);
      if (!index || *index.data < 0 || *index.data >= 128)
        return failure<ScanLayout>("invalid_scan_layout", "声音扫描索引无效");
      const auto type = attributes_.read_text(base.string() + "_type");
      if (!type) return failure<ScanLayout>(*type.error);
      fields.push_back({channel, static_cast<unsigned>(*index.data), *type.data});
    }
    auto layout = make_scan_layout(std::move(fields));
    if (!layout) return layout;
    for (const auto &field : layout.data->fields) {
      const bool is_sample = field.spec.name == Contract::sample_channel;
      const bool is_timestamp = field.spec.name == Contract::timestamp_channel;
      if (field.type.value_bits != (is_sample ? 32u : is_timestamp ? 64u : 16u) || field.type.is_signed != (is_sample || is_timestamp))
        return failure<ScanLayout>("invalid_sound_layout", "声音扫描字段符号或有效位宽不符");
    }
    return layout;
  }
  std::optional<Error> verify_parameters() {
    for (const auto &setting : std::array<std::pair<const char *, std::size_t>, 2>{{
        {"sampling_frequency", Contract::sample_rate_hz}, {"sound_batch_samples", Contract::batch_samples}}}) {
      const auto text = attributes_.read_text(mapping_.sound_path / setting.first);
      if (!text) return text.error;
      const auto value = parse_integer(*text.data);
      if (!value || *value.data != static_cast<std::int64_t>(setting.second))
        return Error{"unsupported_sound_parameters", "当前仅支持驱动的固定声音单批参数"};
    }
    return std::nullopt;
  }
  // 成功 data 例 "realtime"/"monotonic"；只在节点不存在时用 "unknown"，其他读取错误仍向上传递。
  Result<std::string> read_clock() {
    const auto clock = attributes_.read_text(mapping_.sound_path / "current_timestamp_clock");
    if (clock || !clock.error || clock.error->system_errno != ENOENT) return clock;
    return {std::string("unknown"), std::nullopt};
  }

  SysfsIo &attributes_;
  IioStream &stream_;
  const DeviceMapping &mapping_;
  OperationContext &operation_;
  IioSession resources_;
  std::uint32_t captures_before_ = 0;
  std::uint64_t initial_config_version_ = 0;
  std::string initial_mode_; // 开始会话时的 requested_mode，如 "feature"、"raw"、"alternating"；从驱动读取，用于检测中途配置变化。
  ScanLayout layout_;
  std::string layout_description_; // 自动生成并整串比较的布局描述，如前缀 "record_bytes=16;in_count0_sound:index=0,type=le:s32/32>>0,offset=0"，不是待写配置。
  std::string source_clock_; // 会话读取的 IIO 时钟名，例 "realtime"、"monotonic"，缺少时钟节点则为 "unknown"；不手填。
};
} // namespace

// revision/generation/operation_id 例 "cfg-9ab7d2" / "device-314159265-0-1" / "sound-1a2b3c4d-1"，由 Collector 和队列传入。
SoundCaptureOutcome capture_sound(const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id, const std::atomic<bool> &stopping,
    IioDeviceIo *device_io, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  SoundCaptureOutcome outcome;
  std::shared_ptr<SoundBatch> candidate;
  std::unique_ptr<IioDeviceIo> native;
  run_operation(outcome.report, DeviceRole::sound, OperationKind::batch_capture,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (!device_io) { native = make_native_iio_io(DeviceRole::sound); device_io = native.get(); }
    SoundCaptureSession session(*device_io, *device_io, *device_io, mapping, operation);
    if (const auto error = session.acquire(stopping)) return error;
    if (const auto error = session.configure()) return error;
    if (const auto error = session.start(stopping)) return error;
    operation.phase(OperationPhase::reading);
    auto samples = consume_sound_stream(*device_io, {session.layout(), stopping, deadline, [&] {
      return device_io->write_text(mapping.feature_path / "sensor_sound_capture", "1");
    }});
    operation.phase(OperationPhase::validating);
    if (!samples) return samples.error;
    const auto quality = session.verify_completed_batch();
    if (!quality) return quality.error;
    candidate = std::make_shared<SoundBatch>();
    candidate->id = operation_id + "-sound";
    candidate->operation_id = operation_id;
    candidate->revision = revision;
    candidate->device_generation = generation;
    candidate->source_clock = session.source_clock();
    candidate->samples = std::move(samples.data->values);
    candidate->first_iio_timestamp_ns = samples.data->first_timestamp_ns;
    candidate->last_iio_timestamp_ns = samples.data->last_timestamp_ns;
    candidate->quality = *quality.data;
    candidate->completed_at = utc_now();
    return std::nullopt;
  });
  if (outcome.report.succeeded()) outcome.batch = std::move(candidate);
  return outcome;
}
} // namespace edgesense
