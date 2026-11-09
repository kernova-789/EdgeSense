#include "sensor/sound_capture.hpp"

#include "domain/sound_contract.hpp"
#include "sensor/acquisition_state.hpp"
#include "sensor/sensor.hpp"
#include "sensor/sound_stream.hpp"
#include <algorithm>
#include <cerrno>

namespace edgesense {
namespace {
namespace fs = std::filesystem;
using Contract = SoundHardwareContract;

Result<SoundStatus> read_sound_status(SoundSysfsIo &attributes, const fs::path &sound) {
  const auto text = attributes.read_text(sound / "sound_capture_status");
  if (!text) return failure<SoundStatus>(*text.error);
  return parse_sound_status(*text.data);
}

Result<AcquisitionState> read_sound_schedule(SoundSysfsIo &attributes, const fs::path &feature) {
  const auto text = attributes.read_text(feature / "sensor_acquisition_status");
  if (!text) return failure<AcquisitionState>({"acquisition_status_unavailable", "无法读取新版驱动调度状态",
                                            text.error ? text.error->system_errno : 0});
  const auto state = parse_acquisition_state(*text.data);
  if (!state) return state;
  std::optional<std::string> alternating_sound;
  if (state.data->requested_mode == "alternating" || state.data->applied_mode == "alternating") {
    alternating_sound = attributes.read_text(feature / "sensor_alternating_sound_en").data;
    const auto confirmed_text = attributes.read_text(feature / "sensor_acquisition_status");
    if (!confirmed_text) return failure<AcquisitionState>(*confirmed_text.error);
    const auto confirmed = parse_acquisition_state(*confirmed_text.data);
    if (!confirmed || confirmed.data->config_version != state.data->config_version ||
        confirmed.data->applied_config_version != state.data->applied_config_version)
      return failure<AcquisitionState>("capture_context_changed", "读取声音路线开关期间调度配置变化");
  }
  if (const auto error = manual_sound_schedule_error(*state.data, alternating_sound))
    return failure<AcquisitionState>(*error);
  return state;
}

// 会话只拥有自己的声音 Buffer 和设备句柄，不借用或回滚任何采集配置。
class SoundCaptureSession {
public:
  SoundCaptureSession(SoundSysfsIo &attributes, IioStream &stream, SoundDeviceAccess &access,
      const DeviceMapping &mapping, SoundCaptureEvidence &evidence, bool &cleanup_required)
      : attributes_(attributes), stream_(stream), access_(access), mapping_(mapping),
        evidence_(evidence), cleanup_required_(cleanup_required) {}
  SoundCaptureSession(const SoundCaptureSession &) = delete;
  SoundCaptureSession &operator=(const SoundCaptureSession &) = delete;
  ~SoundCaptureSession() noexcept {
    try { stop_owned_buffer(); }
    catch (const std::exception &error) { record_cleanup_exception(error.what()); }
    catch (...) { record_cleanup_exception("声音 Buffer 清理出现未知异常"); }
    stream_.close_stream();
    if (ownership_attempted_) access_.release();
  }

  std::optional<Error> acquire(const std::atomic<bool> &stopping) {
    if (stopping.load()) return Error{"service_stopping", "服务正在停止，未触发声音采集"};
    if (mapping_.model != "xyzs") return Error{"model_not_supported", "此型号不支持声音采集"};
    if (mapping_.feature_path.empty() || mapping_.sound_path.empty())
      return Error{"device_missing", "声音或特征 IIO 设备缺失"};
    ownership_attempted_ = true;
    if (const auto error = access_.acquire(mapping_)) return error;
    const auto identity = access_.identity(mapping_);
    if (!identity) return identity.error;
    identity_ = *identity.data;
    const auto buffer = attributes_.read_text(mapping_.sound_path / "buffer/enable");
    if (!buffer) return buffer.error;
    if (*buffer.data != "0") return Error{"external_buffer_active", "声音 Buffer 已被其他消费者启用"};
    const auto online = attributes_.read_text(mapping_.feature_path / "sensor_online");
    if (!online) return online.error;
    if (*online.data != "1") return Error{"device_offline", "设备未在线，未触发声音采集"};
    const auto status = read_sound_status(attributes_, mapping_.sound_path);
    if (!status) return status.error;
    evidence_.before_status = *status.data;
    if (status.data->active) return Error{"device_busy", "驱动已有声音动作"};
    const auto schedule = read_sound_schedule(attributes_, mapping_.feature_path);
    if (!schedule) return schedule.error;
    schedule_ = *schedule.data;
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
    if (const auto error = verify_identity()) return error;
    buffer_owned_ = true; // 从首次配置写开始，所有退出路径均需确认基准停流态。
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
    evidence_.scan_layout = describe_scan_layout(layout_);
    if (const auto error = verify_parameters()) return error;
    const auto clock = read_clock();
    if (!clock) return clock.error;
    evidence_.source_clock = *clock.data;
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
    if (const auto error = stream_.open_stream(mapping_.sound_path)) return error;
    if (const auto error = verify_identity()) return error;
    if (const auto error = confirm_schedule()) return error;
    if (const auto error = attributes_.write_text(mapping_.sound_path / "buffer/enable", "1")) return error;
    const auto enabled = attributes_.read_text(mapping_.sound_path / "buffer/enable");
    if (!enabled) return enabled.error;
    if (*enabled.data != "1") return Error{"configuration_unconfirmed", "声音 Buffer 未确认启用"};
    const auto previous = stream_.read_stream(layout_.record_size_bytes * Contract::buffer_length);
    if (!previous) return previous.error;
    if (!previous.data->empty()) return Error{"stale_iio_data", "声音 Buffer 含未知旧数据，未触发新批次"};
    if (const auto error = confirm_schedule()) return error;
    if (stopping.load()) return Error{"service_stopping", "服务停止，未触发声音采集"};
    return verify_identity();
  }

  std::optional<Error> audit() {
    if (const auto error = verify_identity()) return error;
    const auto layout = read_layout();
    if (!layout || describe_scan_layout(*layout.data) != evidence_.scan_layout)
      return Error{"capture_context_changed", "声音采集期间扫描布局发生变化"};
    const auto enabled = attributes_.read_text(mapping_.sound_path / "buffer/enable");
    if (!enabled) return enabled.error;
    if (*enabled.data != "1") return Error{"capture_context_changed", "声音采集期间 Buffer 被关闭"};
    if (const auto error = verify_parameters()) return error;
    if (const auto error = confirm_schedule()) return error;
    const auto clock = read_clock();
    if (!clock || *clock.data != evidence_.source_clock)
      return Error{"capture_context_changed", "声音采集期间时间戳时钟发生变化"};
    const auto status = read_sound_status(attributes_, mapping_.sound_path);
    if (!status) return status.error;
    evidence_.after_status = *status.data;
    const auto &after = *status.data;
    if (after.active || after.packets != Contract::packets || after.sequence_gaps || after.crc_errors ||
        after.ignored_bytes || after.buffer_drops || after.error ||
        after.captures != static_cast<std::uint32_t>(evidence_.before_status->captures + std::uint32_t{1}))
      return Error{"invalid_sound_quality", "声音最终状态或完成计数未通过校验"};
    return std::nullopt;
  }

  const ScanLayout &layout() const { return layout_; }
private:
  std::optional<Error> verify_identity() {
    const auto current = access_.identity(mapping_);
    if (!current || *current.data != identity_)
      return Error{"device_changed", "声音会话的 IIO 设备身份已变化"};
    return std::nullopt;
  }
  std::optional<Error> confirm_schedule() {
    const auto current = read_sound_schedule(attributes_, mapping_.feature_path);
    if (!current) return current.error;
    if (current.data->config_version != schedule_.config_version ||
        current.data->requested_mode != schedule_.requested_mode)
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
      const bool sound = field.spec.name == Contract::sample_channel;
      const bool stamp = field.spec.name == Contract::timestamp_channel;
      if (field.type.value_bits != (sound ? 32u : stamp ? 64u : 16u) || field.type.is_signed != (sound || stamp))
        return failure<ScanLayout>("invalid_sound_layout", "声音扫描字段符号或有效位宽不符");
    }
    return layout;
  }
  std::optional<Error> verify_parameters() {
    for (const auto &setting : std::array<std::pair<const char *, std::size_t>, 2>{{
        {"sampling_frequency", Contract::frequency}, {"sound_batch_samples", Contract::batch_samples}}}) {
      const auto text = attributes_.read_text(mapping_.sound_path / setting.first);
      if (!text) return text.error;
      const auto value = parse_integer(*text.data);
      if (!value || *value.data != static_cast<std::int64_t>(setting.second))
        return Error{"unsupported_sound_parameters", "当前仅支持驱动的固定声音单批参数"};
    }
    return std::nullopt;
  }
  Result<std::string> read_clock() {
    const auto clock = attributes_.read_text(mapping_.sound_path / "current_timestamp_clock");
    if (clock || !clock.error || clock.error->system_errno != ENOENT) return clock;
    return {std::string("unknown"), std::nullopt};
  }
  void record_cleanup_error(Error error) {
    cleanup_required_ = true;
    evidence_.cleanup_errors.push_back(std::move(error));
  }
  void record_cleanup_exception(const char *message) noexcept {
    cleanup_required_ = true;
    try { evidence_.cleanup_errors.push_back({"cleanup_failed", message}); }
    catch (...) {} // 即使记录错误时分配失败，仍需关闭流并释放设备锁。
  }
  void stop_owned_buffer() {
    if (!buffer_owned_) return;
    if (const auto error = verify_identity()) { record_cleanup_error(*error); return; }
    if (const auto error = attributes_.write_text(mapping_.sound_path / "buffer/enable", "0")) {
      record_cleanup_error(*error);
      return;
    }
    const auto disabled = attributes_.read_text(mapping_.sound_path / "buffer/enable");
    if (!disabled) record_cleanup_error(*disabled.error);
    else if (*disabled.data != "0")
      record_cleanup_error({"cleanup_unconfirmed", "声音 Buffer 未确认关闭"});
  }

  SoundSysfsIo &attributes_;
  IioStream &stream_;
  SoundDeviceAccess &access_;
  const DeviceMapping &mapping_;
  SoundCaptureEvidence &evidence_;
  bool &cleanup_required_;
  bool ownership_attempted_ = false;
  bool buffer_owned_ = false;
  std::string identity_;
  AcquisitionState schedule_;
  ScanLayout layout_;
};

Result<std::shared_ptr<SoundBatch>> run_capture(SoundCaptureSession &session, SoundSysfsIo &attributes,
    IioStream &stream, const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id, const std::atomic<bool> &stopping,
    std::chrono::steady_clock::time_point deadline, SoundCaptureEvidence &evidence) {
  if (const auto error = session.acquire(stopping)) return failure<std::shared_ptr<SoundBatch>>(*error);
  if (const auto error = session.configure()) return failure<std::shared_ptr<SoundBatch>>(*error);
  if (const auto error = session.start(stopping)) return failure<std::shared_ptr<SoundBatch>>(*error);
  auto samples = consume_sound_stream(stream, {session.layout(), stopping, deadline, [&] {
    return attributes.write_text(mapping.feature_path / "sensor_sound_capture", "1");
  }}, evidence);
  if (!samples) {
    // 失败后只补充可读的质量证据，补充过程的异常不覆盖原始收流错误。
    try { session.audit(); } catch (...) {}
    return failure<std::shared_ptr<SoundBatch>>(*samples.error);
  }
  if (const auto error = session.audit()) return failure<std::shared_ptr<SoundBatch>>(*error);
  auto batch = std::make_shared<SoundBatch>();
  batch->id = operation_id + "-sound";
  batch->operation_id = operation_id;
  batch->revision = revision;
  batch->device_generation = generation;
  batch->source_clock = evidence.source_clock;
  batch->samples = std::move(samples.data->values);
  batch->first_iio_timestamp_ns = samples.data->first_timestamp_ns;
  batch->last_iio_timestamp_ns = samples.data->last_timestamp_ns;
  batch->quality = *evidence.after_status;
  batch->at = utc_now();
  return {std::move(batch), std::nullopt};
}
} // namespace

SoundCaptureOutcome capture_sound(const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id, const std::atomic<bool> &stopping,
    SoundDeviceIo *device_io, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  SoundCaptureOutcome outcome;
  std::shared_ptr<SoundBatch> candidate;
  std::unique_ptr<SoundDeviceIo> native;
  try {
    if (!device_io) { native = make_native_sound_io(); device_io = native.get(); }
    SoundCaptureSession session(*device_io, *device_io, *device_io, mapping,
                                outcome.evidence, outcome.cleanup_required);
    auto result = run_capture(session, *device_io, *device_io, mapping, revision, generation,
                              operation_id, stopping, deadline, outcome.evidence);
    if (result) candidate = std::move(*result.data);
    outcome.error = std::move(result.error);
  } catch (const std::exception &error) {
    outcome.error = Error{"sound_capture_failed", error.what()};
  } catch (...) {
    outcome.error = Error{"sound_capture_failed", "声音采集出现未知异常"};
  }
  // 此时线程已回收，RAII 已执行停流和资源释放；未确认的清理单独报告。
  if (outcome.cleanup_required && !outcome.error)
    outcome.error = Error{"cleanup_required", "声音数据已检查，但 Buffer 清理未确认"};
  if (!outcome.error && !outcome.cleanup_required) outcome.batch = std::move(candidate);
  return outcome;
}

} // namespace edgesense
