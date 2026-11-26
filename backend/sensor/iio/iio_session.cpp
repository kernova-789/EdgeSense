#include "sensor/iio/iio_session.hpp"

#include <algorithm>
#include <thread>

namespace edgesense {

IioSession::IioSession(IioDeviceIo &io,
    const DeviceMapping &mapping, DeviceRole role, OperationContext &operation)
    : io_(io), mapping_(mapping),
      endpoint_(role_path(mapping, role)), operation_(operation) {}

IioSession::~IioSession() noexcept {
  operation_.phase(OperationPhase::cleaning_up);
  try { stop_buffer(); }
  catch (const std::exception &error) { operation_.cleanup_exception(error.what()); }
  catch (...) { operation_.cleanup_exception("IIO Buffer 清理出现未知异常"); }
  io_.close_stream();
  if (ownership_attempted_) io_.release();
}

std::optional<Error> IioSession::acquire(const std::string &expected_identity) {
  if (ownership_attempted_) return Error{"invalid_session_state", "IIO 会话已尝试取得设备"};
  if (endpoint_.empty()) return Error{"device_missing", "IIO 端点缺失"};
  ownership_attempted_ = true;
  if (const auto error = io_.acquire(mapping_, expected_identity)) return error;
  const auto identity = io_.stream_identity(mapping_);
  if (!identity) return identity.error;
  identity_ = *identity.data;
  const auto buffer = io_.read_text(endpoint_ / "buffer/enable");
  if (!buffer) return buffer.error;
  if (*buffer.data != "0") return Error{"external_buffer_active", "IIO Buffer 已有消费者"};
  phase_ = Phase::acquired;
  return std::nullopt;
}

std::optional<Error> IioSession::verify_identity() {
  const auto current = io_.stream_identity(mapping_);
  if (!current || *current.data != identity_)
    return Error{"device_changed", "IIO 会话的设备身份已变化"};
  return std::nullopt;
}

std::optional<Error> IioSession::start_stream(const std::function<std::optional<Error>()> &before_enable) {
  if (phase_ != Phase::configured) return Error{"invalid_session_state", "IIO 会话尚未配置"};
  phase_ = Phase::consumed; // Failed setup must unwind before another attempt.
  if (const auto error = io_.open_stream(endpoint_)) return error;
  if (before_enable) {
    if (const auto error = before_enable()) return error;
  }
  if (const auto error = verify_identity()) return error;
  if (const auto error = io_.write_text(endpoint_ / "buffer/enable", "1")) return error;
  const auto enabled = io_.read_text(endpoint_ / "buffer/enable");
  if (!enabled) return enabled.error;
  if (*enabled.data != "1") return Error{"configuration_unconfirmed", "IIO Buffer 未确认启用"};
  const auto previous = io_.read_stream(read_size_);
  if (!previous) return previous.error;
  if (!previous.data->empty()) return Error{"stale_iio_data", "IIO Buffer 含未知旧数据"};
  phase_ = Phase::streaming;
  return std::nullopt;
}

void IioSession::stop_buffer() {
  if (!buffer_owned_) return;
  if (const auto error = verify_identity()) { operation_.cleanup_error(*error); return; }
  if (const auto error = io_.write_text(endpoint_ / "buffer/enable", "0")) {
    operation_.cleanup_error(*error);
    return;
  }
  const auto disabled = io_.read_text(endpoint_ / "buffer/enable");
  if (!disabled) operation_.cleanup_error(*disabled.error);
  else if (*disabled.data != "0") operation_.cleanup_error({"cleanup_unconfirmed", "IIO Buffer 未确认关闭"});
}

std::optional<Error> IioSession::configure(const std::vector<std::string> &channels,
    std::size_t length, std::size_t watermark) {
  if (phase_ != Phase::acquired) return Error{"invalid_session_state", "IIO 会话尚未取得设备"};
  phase_ = Phase::consumed;
  if (!length || !watermark || watermark > length)
    return Error{"invalid_buffer_settings", "IIO Buffer 长度或水位无效"};
  auto available = io_.scan_channels(endpoint_);
  if (!available) return available.error;
  auto required = channels;
  std::sort(required.begin(), required.end());
  std::sort(available.data->begin(), available.data->end());
  if (required.empty() || std::adjacent_find(required.begin(), required.end()) != required.end() ||
      !std::includes(available.data->begin(), available.data->end(), required.begin(), required.end()))
    return Error{"invalid_scan_layout", "所请求的 IIO 扫描通道为空、重复或不存在"};
  if (const auto error = verify_identity()) return error;
  buffer_owned_ = true;
  for (const auto &channel : *available.data) {
    const bool selected = std::binary_search(required.begin(), required.end(), channel);
    if (const auto error = io_.write_text(endpoint_ / "scan_elements" / (channel + "_en"), selected ? "1" : "0"))
      return error;
  }
  const std::array settings{std::pair{"buffer/length", length}, std::pair{"buffer/watermark", watermark}};
  for (const auto &[name, value] : settings)
    if (const auto error = io_.write_text(endpoint_ / name, std::to_string(value))) return error;

  auto layout = read_layout();
  if (!layout) return layout.error;
  std::vector<std::string> enabled_channels;
  for (const auto &field : layout.data->fields) enabled_channels.push_back(field.spec.name);
  std::sort(enabled_channels.begin(), enabled_channels.end());
  if (enabled_channels != required)
    return Error{"configuration_unconfirmed", "IIO 扫描通道读回与请求不符"};
  for (const auto &[name, value] : settings) {
    const auto actual = io_.read_text(endpoint_ / name);
    if (!actual) return actual.error;
    if (*actual.data != std::to_string(value))
      return Error{"configuration_unconfirmed", "IIO Buffer 参数读回不一致"};
  }
  layout_ = std::move(*layout.data);
  if (length > max_scan_buffer_bytes / layout_.record_size_bytes)
    return Error{"invalid_scan_layout", "IIO Buffer 超过用户态收流上限"};
  // 保证 read() 请求整记录，同时将解码临时内存限制在单次读取粒度。
  constexpr std::size_t chunk_bytes = 256u * 1024u;
  const auto records_per_read = std::max<std::size_t>(1, chunk_bytes / layout_.record_size_bytes);
  read_size_ = std::min(length, records_per_read) * layout_.record_size_bytes;
  phase_ = Phase::configured;
  return std::nullopt;
}

Result<ScanLayout> IioSession::read_layout() const {
  auto channels = io_.scan_channels(endpoint_);
  if (!channels) return failure<ScanLayout>(*channels.error);
  std::vector<ScanFieldSpec> fields;
  for (const auto &channel : *channels.data) {
    const auto base = (endpoint_ / "scan_elements" / channel).string();
    const auto enabled = io_.read_text(base + "_en");
    if (!enabled) return failure<ScanLayout>(*enabled.error);
    if (*enabled.data == "0") continue;
    if (*enabled.data != "1")
      return failure<ScanLayout>("configuration_unconfirmed", "IIO 扫描字段开关无效");
    const auto index_text = io_.read_text(base + "_index");
    if (!index_text) return failure<ScanLayout>(*index_text.error);
    const auto index = parse_integer(*index_text.data);
    if (!index || *index.data < 0 || *index.data >= 128)
      return failure<ScanLayout>("invalid_scan_layout", "IIO 扫描索引无效");
    const auto type = io_.read_text(base + "_type");
    if (!type) return failure<ScanLayout>(*type.error);
    fields.push_back({channel, static_cast<unsigned>(*index.data), *type.data});
  }
  return make_scan_layout(std::move(fields));
}

std::optional<Error> IioSession::verify_stream_layout() {
  if (const auto error = verify_identity()) return error;
  const auto current = read_layout();
  if (!current || describe_scan_layout(*current.data) != describe_scan_layout(layout_))
    return Error{"capture_context_changed", "IIO 扫描布局发生变化"};
  const auto enabled = io_.read_text(endpoint_ / "buffer/enable");
  if (!enabled) return enabled.error;
  if (*enabled.data != "1") return Error{"capture_context_changed", "IIO Buffer 已关闭"};
  return std::nullopt;
}

std::optional<Error> IioSession::capture_with_blocking_trigger(std::size_t count,
    const std::atomic<bool> &stopping, std::chrono::steady_clock::time_point deadline,
    std::function<std::optional<Error>()> trigger,
    const std::function<std::optional<Error>(const ScanRecord &)> &accept) {
  if (phase_ != Phase::streaming) return Error{"invalid_session_state", "IIO 会话未准备好接收批次"};
  phase_ = Phase::consumed;
  if (!count) return Error{"invalid_batch_size", "IIO 批次记录数必须为正"};
  if (const auto validation = verify_stream_layout()) return validation;
  if (stopping.load()) return Error{"service_stopping", "服务停止，采集尚未触发"};
  if (std::chrono::steady_clock::now() >= deadline) return Error{"capture_timeout", "采集超时，尚未触发"};
  ScanStreamDecoder decoder(layout_, count);
  AsyncDeviceAction writer(std::move(trigger));
  constexpr auto poll_interval = std::chrono::milliseconds{25};
  std::optional<Error> error;
  bool read_failed = false;
  const auto fail = [&](Error failure) {
    if (!error) error = std::move(failure);
  };
  for (;;) {
    try {
      if (const auto wait_error = io_.wait_stream(poll_interval)) {
        fail(*wait_error);
        read_failed = true;
      }
    } catch (const std::exception &failure) {
      fail({"iio_stream_failed", failure.what()});
      read_failed = true;
    } catch (...) {
      fail({"iio_stream_failed", "等待 IIO 流时出现未知异常"});
      read_failed = true;
    }
    const bool trigger_finished = writer.done();
    bool empty = false;
    try {
      for (unsigned attempt = 0; attempt < 32; ++attempt) {
        const auto bytes = io_.read_stream(read_size_);
        if (!bytes) {
          fail(*bytes.error);
          read_failed = true;
          break;
        }
        if (bytes.data->empty()) { empty = true; break; }
        // 即使校验失败，也继续消费，直到同步写返回。
        if (read_failed) continue;
        const auto records = decoder.feed(bytes.data->data(), bytes.data->size());
        if (!records) {
          fail(*records.error);
          read_failed = true;
          continue;
        }
        for (const auto &record : *records.data) {
          if (const auto invalid = accept(record)) {
            fail(*invalid);
            read_failed = true;
            break;
          }
        }
      }
    } catch (const std::exception &failure) {
      fail({"iio_stream_failed", failure.what()});
      read_failed = true;
    } catch (...) {
      fail({"iio_stream_failed", "消费 IIO 流时出现未知异常"});
      read_failed = true;
    }
    if (std::chrono::steady_clock::now() > deadline)
      fail({"capture_timeout", "采集超时，等待同步触发返回并收尾"});
    if (stopping.load()) fail({"service_stopping", "服务停止，等待在途采集收尾"});
    if (trigger_finished && (empty || read_failed)) break;
    if (read_failed) std::this_thread::sleep_for(poll_interval);
  }
  if (writer.error()) fail(*writer.error());
  if (const auto decode_error = decoder.finish()) fail(*decode_error);
  if (decoder.decoded_record_count() != count)
    fail({"incomplete_scan_batch", "IIO 扫描记录数与请求不符"});
  if (error) return error;
  operation_.phase(OperationPhase::validating);
  return verify_stream_layout();
}

std::optional<Error> IioSession::consume_stream(const std::atomic<bool> &stopping,
    const std::function<bool()> &keep_running,
    const std::function<std::optional<Error>(const std::vector<ScanRecord> &, bool idle)> &on_records) {
  if (phase_ != Phase::streaming) return Error{"invalid_session_state", "IIO 会话未准备好接收连续流"};
  phase_ = Phase::consumed;
  if (const auto validation = verify_stream_layout()) return validation;
  operation_.phase(OperationPhase::reading);
  ScanStreamDecoder decoder(layout_);
  constexpr auto poll_interval = std::chrono::milliseconds{25};
  const auto drain_once = [&](std::vector<ScanRecord> &out) -> std::optional<Error> {
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
      const auto bytes = io_.read_stream(read_size_);
      if (!bytes) return bytes.error;
      if (bytes.data->empty()) break;
      auto records = decoder.feed(bytes.data->data(), bytes.data->size());
      if (!records) return records.error;
      out.insert(out.end(), std::make_move_iterator(records.data->begin()),
                 std::make_move_iterator(records.data->end()));
    }
    return std::nullopt;
  };
  std::optional<Error> error;
  while (!stopping.load() && keep_running()) {
    try {
      if (const auto wait_error = io_.wait_stream(poll_interval)) {
        error = wait_error;
        break;
      }
      std::vector<ScanRecord> records;
      if (const auto read_error = drain_once(records)) {
        error = read_error;
        break;
      }
      if (const auto callback_error = on_records(records, records.empty())) {
        error = callback_error;
        break;
      }
    } catch (const std::exception &failure) {
      error = Error{"iio_stream_failed", failure.what()};
      break;
    } catch (...) {
      error = Error{"iio_stream_failed", "消费连续 IIO 流时出现未知异常"};
      break;
    }
  }
  if (!error && !stopping.load()) {
    try {
      std::vector<ScanRecord> tail;
      error = drain_once(tail);
      if (!error && !tail.empty()) error = on_records(tail, false);
    } catch (const std::exception &failure) {
      error = Error{"iio_stream_failed", failure.what()};
    } catch (...) {
      error = Error{"iio_stream_failed", "收尾排空连续 IIO 流时出现未知异常"};
    }
  }
  if (!error && !stopping.load()) error = decoder.finish();
  if (error) return error;
  operation_.phase(OperationPhase::validating);
  return verify_stream_layout();
}

} // namespace edgesense
