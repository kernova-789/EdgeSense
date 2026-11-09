#include "sensor/sound_stream.hpp"

#include "domain/sound_contract.hpp"
#include <exception>
#include <limits>
#include <thread>

namespace edgesense {
namespace {
using Contract = SoundHardwareContract;
constexpr auto poll_interval = std::chrono::milliseconds{25};
constexpr unsigned reads_per_poll = 32;

// 写线程只能在消费者退出前回收；即使收流抛出异常，也不能提前停 Buffer。
class PendingSoundTrigger {
public:
  explicit PendingSoundTrigger(std::function<std::optional<Error>()> trigger)
      : worker_([this, trigger = std::move(trigger)] {
          try { error_ = trigger(); }
          catch (const std::exception &error) { error_ = Error{"trigger_failed", error.what()}; }
          catch (...) { error_ = Error{"trigger_failed", "声音触发出现未知异常"}; }
          done_.store(true, std::memory_order_release);
        }) {}
  ~PendingSoundTrigger() { if (worker_.joinable()) worker_.join(); }
  PendingSoundTrigger(const PendingSoundTrigger &) = delete;
  PendingSoundTrigger &operator=(const PendingSoundTrigger &) = delete;
  bool done() const { return done_.load(std::memory_order_acquire); }
  const std::optional<Error> &error() const { return error_; } // 只在 done 后访问。
private:
  std::optional<Error> error_;
  std::atomic<bool> done_{false};
  std::thread worker_;
};

struct StreamCaptureContext {
  ScanStreamDecoder decoder;
  SoundSamples samples;
  std::optional<Error> error;
  bool reading_failed = false;

  explicit StreamCaptureContext(const ScanLayout &layout) : decoder(layout, Contract::batch_samples) {
    samples.values.reserve(Contract::batch_samples);
  }
  void fail(Error failure) { if (!error) error = std::move(failure); }
  void fail_read(Error failure) { fail(std::move(failure)); reading_failed = true; }

  void accept(const std::vector<std::uint8_t> &bytes) {
    if (reading_failed) return;
    const auto records = decoder.feed(bytes.data(), bytes.size());
    if (!records) { fail_read(*records.error); return; }
    for (const auto &record : *records.data) {
      const auto index = samples.values.size();
      const auto stamp = record.at(Contract::timestamp_channel);
      const auto sample = record.at(Contract::sample_channel);
      if (record.at(Contract::sequence_channel) != static_cast<std::int64_t>(index / Contract::samples_per_packet) ||
          record.at(Contract::index_channel) != static_cast<std::int64_t>(index % Contract::samples_per_packet) ||
          stamp <= 0 || stamp < samples.last_timestamp_ns ||
          sample < std::numeric_limits<std::int32_t>::min() || sample > std::numeric_limits<std::int32_t>::max()) {
        fail_read({"invalid_sound_samples", "声音序号、样本或源时间戳校验失败"});
        return;
      }
      if (index == 0) samples.first_timestamp_ns = stamp;
      samples.last_timestamp_ns = stamp;
      samples.values.push_back(static_cast<std::int32_t>(sample));
    }
  }
};
} // namespace

Result<SoundSamples> consume_sound_stream(IioStream &stream, const SoundStreamRequest &request,
                                        SoundCaptureEvidence &evidence) {
  if (!request.layout.record_size_bytes ||
      request.layout.record_size_bytes > std::numeric_limits<std::size_t>::max() / Contract::buffer_length)
    return failure<SoundSamples>("invalid_scan_layout", "声音扫描记录长度无效");
  if (request.stopping.load()) return failure<SoundSamples>("service_stopping", "服务停止，未触发声音采集");
  // 分配解码状态及样本容量之后才创建触发线程。
  StreamCaptureContext context(request.layout);
  evidence.trigger_attempted = true;
  PendingSoundTrigger trigger(request.trigger);
  for (;;) {
    try {
      if (const auto error = stream.wait_stream(poll_interval)) context.fail_read(*error);
    } catch (const std::exception &error) { context.fail_read({"sound_capture_failed", error.what()}); }
    catch (...) { context.fail_read({"sound_capture_failed", "等待声音流时出现未知异常"}); }
    // 完成标志必须先于最终空读：空读后才完成的触发还可能发布数据。
    const bool completed_before_drain = trigger.done();
    bool empty = false;
    try {
      for (unsigned drain = 0; drain < reads_per_poll; ++drain) {
        auto bytes = stream.read_stream(request.layout.record_size_bytes * Contract::buffer_length);
        if (!bytes) { context.fail_read(*bytes.error); empty = true; break; }
        if (bytes.data->empty()) { empty = true; break; }
        evidence.received_bytes += bytes.data->size();
        context.accept(*bytes.data);
      }
    } catch (const std::exception &error) { context.fail_read({"sound_capture_failed", error.what()}); }
    catch (...) { context.fail_read({"sound_capture_failed", "读取声音流时出现未知异常"}); }
    if (std::chrono::steady_clock::now() > request.deadline)
      context.fail({"sound_capture_timeout", "声音采集超时；未重发触发，等待在途写返回并收尾"});
    if (request.stopping.load())
      context.fail({"service_stopping", "服务停止中；在途声音动作继续收流并清理"});
    if (completed_before_drain && (empty || context.reading_failed)) break;
    if (context.reading_failed) std::this_thread::sleep_for(poll_interval);
  }
  evidence.trigger_succeeded = !trigger.error();
  if (trigger.error()) context.fail(*trigger.error());
  if (const auto error = context.decoder.finish()) context.fail(*error);
  evidence.received_samples = evidence.received_bytes / request.layout.record_size_bytes;
  if (context.samples.values.size() != Contract::batch_samples)
    context.fail({"incomplete_sound_batch", "未收到恰好 4096 条有效声音扫描记录"});
  if (context.error) return failure<SoundSamples>(*context.error);
  return {std::move(context.samples), std::nullopt};
}

} // namespace edgesense
