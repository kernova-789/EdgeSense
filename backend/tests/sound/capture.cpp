#include "sensor/iio/scan.hpp"
#include "sensor/sound/capture.hpp"
#include "sensor/iio/acquisition_state.hpp"
#include "sensor/sound/stream.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>

using namespace edgesense;
namespace fs = std::filesystem;

namespace {
int checks = 0;
void check(bool condition, const char *message) {
  if (!condition) throw std::runtime_error(message);
  ++checks;
}

void put(std::vector<std::uint8_t> &bytes, std::size_t offset, std::uint64_t value,
         unsigned width, bool little = true) {
  for (unsigned index = 0; index < width; ++index)
    bytes[offset + (little ? index : width - index - 1)] = static_cast<std::uint8_t>(value >> (index * 8));
}

void scan_tests() {
  auto layout = make_scan_layout({{"in_timestamp", 3, "le:s64/64>>0"},
    {"sample", 0, "le:s12/16>>4"}, {"sequence", 1, "be:u16/16>>0"}});
  check(layout && layout.data->record_size_bytes == 16 && layout.data->fields.back().byte_offset == 8,
        "natural scan alignment/order failed");
  std::vector<std::uint8_t> bytes(17);
  put(bytes, 1, 0xfff0, 2); // deliberately unaligned record start; signed -1 after shift.
  put(bytes, 3, 1234, 2, false);
  put(bytes, 9, 0x8000000000000000ULL, 8);
  auto decoded = decode_scan_record(*layout.data, bytes.data() + 1, 16);
  check(decoded && decoded.data->at("sample") == -1 && decoded.data->at("sequence") == 1234 &&
    decoded.data->at("in_timestamp") == std::numeric_limits<std::int64_t>::min(),
    "endian/shift/sign/min-int decode failed");
  ScanStreamDecoder stream(*layout.data, 1);
  auto part = stream.feed(bytes.data() + 1, 7);
  check(part && part.data->empty() && stream.finish().has_value(), "fragment not retained");
  part = stream.feed(bytes.data() + 8, 9);
  check(part && part.data->size() == 1 && !stream.finish(), "fragment continuation failed");
  check(!stream.feed(bytes.data() + 1, 16), "extra record accepted");
  for (const auto *type : {"le:s0/16>>0", "le:s17/16>>0", "le:u16/24>>0",
       "le:s12/16>>5", "le:f32/32", "le:s16/16X2>>0", "cpu:s16/16>>0", "le:u64/64>>64"})
    check(!parse_scan_type(type), "unsupported type accepted");
  check(!make_scan_layout({{"a", 0, "le:u16/16"}, {"b", 0, "le:u16/16"}}), "duplicate indices accepted");
  check(parse_scan_type("be:u32/32").data->right_shift == 0, "optional shift not handled");
  check(make_scan_layout({{"x", 0, "le:s16/16"}, {"y", 1, "le:s16/16"},
      {"z", 2, "le:s16/16"}, {"packet", 3, "le:u32/32"}, {"index", 4, "le:u32/32"},
      {"in_timestamp", 5, "le:s64/64"}}).data->record_size_bytes == 24, "raw layout failed");
  auto unsigned64 = make_scan_layout({{"u", 0, "le:u64/64"}});
  std::vector<std::uint8_t> full(8, 0xff);
  check(!decode_scan_record(*unsigned64.data, full.data(), 8), "unsigned overflow silently became negative");
  for (unsigned scenario = 0; scenario < 5; ++scenario) {
    auto malformed = *unsigned64.data;
    if (scenario == 0) malformed.fields[0].type.value_bits = 0;
    if (scenario == 1) malformed.fields[0].type.right_shift = 64;
    if (scenario == 2) malformed.fields[0].type.storage_bits = 24;
    if (scenario == 3) malformed.fields[0].byte_offset = std::numeric_limits<std::size_t>::max();
    if (scenario == 4) malformed.fields.clear();
    check(!decode_scan_record(malformed, full.data(), 8), "malformed public layout accepted");
  }
  std::vector<ScanFieldSpec> feature_fields;
  for (unsigned index = 0; index < 29; ++index)
    feature_fields.push_back({"feature" + std::to_string(index), index,
      index == 28 ? "le:u8/8" : index == 0 ? "le:s16/16" : "le:u16/16"});
  feature_fields.push_back({"in_timestamp", 29, "le:s64/64"});
  const auto feature_layout = make_scan_layout(std::move(feature_fields));
  check(feature_layout && feature_layout.data->record_size_bytes == 72 &&
        feature_layout.data->fields.back().byte_offset == 64, "feature scalar/flag/timestamp72 layout failed");
}

class FakeSoundIo : public IioDeviceIo {
public:
  DeviceMapping mapping{"/physical/serial0-0", "xyzs", "/physical/serial0-0/iio:device1",
                         "/physical/serial0-0/iio:device2", "/physical/serial0-0/iio:device3", {}};
  std::map<fs::path, std::string> files; // 模拟节点路径 → 文本，如 {mapping.sound_path/"buffer/enable", "0"}；仅供主机夹具，不是真实 sysfs。
  std::vector<std::pair<fs::path, std::string>> writes; // 记录模拟写入的路径和值，如 {mapping.sound_path/"buffer/enable", "1"}；用于核对没有额外写命令。
  std::map<fs::path, unsigned> reads;
  std::mutex mutex;
  std::condition_variable condition;
  std::vector<std::uint8_t> bytes;
  std::size_t position = 0;
  unsigned trigger_count = 0;
  std::size_t sample_count = 4096;
  std::size_t chunk = 253;
  bool partial = false;
  bool bad_sequence = false;
  bool bad_timestamp = false;
  bool bad_quality = false;
  bool trigger_eintr = false;
  bool changed = false;
  bool change_on_trigger = false;
  bool cleanup_failure = false;
  bool disable_unconfirmed = false;
  bool change_config = false;
  bool change_version = false;
  bool apply_pending_config = false;
  bool complete_after_empty = false;
  bool writer_waiting = false;
  bool release_trigger = false;
  bool change_clock = false;
  bool opened = false;
  bool owned = false;
  bool premature_cleanup = false;
  bool acquire_failure = false;
  bool configure_exception = false;
  bool stream_exception = false;
  bool cleanup_exception = false;
  bool enable_eintr = false;
  std::atomic<bool> *stop_on_trigger = nullptr;
  std::atomic<bool> trigger_inflight{false};
  unsigned releases = 0;
  unsigned delay_ms = 0;
  std::uint32_t captures = 7;

  FakeSoundIo() {
    for (const auto *role : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path})
      files[*role / "buffer/enable"] = "0";
    files[mapping.feature_path / "sensor_online"] = "1";
    files[mapping.raw_path / "raw_active"] = "0";
    files[mapping.feature_path / "sensor_acquisition_mode"] = "alternating";
    files[mapping.feature_path / "sensor_acquisition_status"] = schedule();
    files[mapping.feature_path / "sensor_alternating_sound_en"] = "0";
    files[mapping.sound_path / "buffer/length"] = "64";
    files[mapping.sound_path / "buffer/watermark"] = "8";
    files[mapping.sound_path / "sampling_frequency"] = "16000";
    files[mapping.sound_path / "sound_batch_samples"] = "4096";
    files[mapping.sound_path / "current_timestamp_clock"] = "realtime";
    files[mapping.sound_path / "sound_capture_status"] = status(0);
    unsigned index = 0;
    for (const auto &name : names()) {
      files[mapping.sound_path / "scan_elements" / (name + "_en")] = "0";
      files[mapping.sound_path / "scan_elements" / (name + "_index")] = std::to_string(index++);
      files[mapping.sound_path / "scan_elements" / (name + "_type")] = name == "in_count0_sound"
        ? "le:s32/32>>0" : name == "in_timestamp" ? "le:s64/64>>0" : "le:u16/16>>0";
    }
  }
  // 返回四个声音字段基本名，例如 "in_count0_sound"；不含 scan_elements/ 或 _type 后缀。
  std::vector<std::string> names() const {
    return {"in_count0_sound", "in_count1_packet_sequence", "in_count2_sample_index", "in_timestamp"};
  }
  // requested/applied 是模式文本，如 "alternating"/"raw"；version 是无符号十进制文本，如 "8"；返回完整模拟调度状态行。
  // 测试也会故意传入边界或非法文本验证解析器，不表示生产允许这些值。
  static std::string schedule(const std::string &requested = "alternating",
      const std::string &applied = "alternating", bool pending = false,
      const std::string &version = "8") {
    return "connection=ready route=raw busy=1 manual_active=1 manual_pending=0 idle_reason=none "
      "requested_mode=" + requested + " applied_mode=" + applied +
      " config_version=" + version + " applied_config_version=" + (pending ? "6" : version) +
      " config_pending=" + (pending ? "1" : "0");
  }
  // 返回完整模拟声音状态，例前缀 "active=0 packets=64"；后接所有质量/完成计数字段，不能只传此示例前缀给解析器。
  std::string status(unsigned packets) const {
    return "active=0 packets=" + std::to_string(packets) + " sequence_gaps=" + (bad_quality ? "1" : "0") +
      " crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=" + std::to_string(captures) + " error=0";
  }
  // 返回 files 中的模拟文本，如 "0"；特定用例可注入 malformed 文本或读取错误，用来验证拒绝路径。
  Result<std::string> read_text(const fs::path &path) override {
    std::lock_guard<std::mutex> lock(mutex);
    ++reads[path];
    if (configure_exception && path == mapping.sound_path / "scan_elements/in_count0_sound_type")
      throw std::runtime_error("injected configuration read exception");
    if (cleanup_exception && trigger_count && path == mapping.sound_path / "buffer/enable" && files.at(path) == "0")
      throw std::runtime_error("injected cleanup read exception");
    const auto found = files.find(path);
    if (found == files.end()) return {std::nullopt, Error{"ENOENT", "missing test attribute", ENOENT}};
    return {found->second, std::nullopt};
  }
  // value 是被测采集器写来的文本，如 "1"（启用/触发）；只在模拟容器记录，不写实际硬件。
  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    if (path == mapping.feature_path / "sensor_sound_capture") {
      trigger_inflight.store(true);
      if (stop_on_trigger) stop_on_trigger->store(true);
      std::this_thread::sleep_for(std::chrono::milliseconds{delay_ms});
      std::unique_lock<std::mutex> lock(mutex);
      if (complete_after_empty) {
        writer_waiting = true;
        condition.wait(lock, [&] { return release_trigger; });
      }
      ++trigger_count;
      writes.emplace_back(path, value);
      ++captures;
      files[mapping.sound_path / "sound_capture_status"] = status(64);
      bytes.resize(sample_count * 16 + (partial ? 1 : 0));
      for (std::size_t i = 0; i < sample_count; ++i) {
        put(bytes, i * 16, static_cast<std::uint32_t>(static_cast<std::int32_t>(i) - 2048), 4);
        put(bytes, i * 16 + 4, bad_sequence && i == 70 ? 0 : i / 64, 2);
        put(bytes, i * 16 + 6, i % 64, 2);
        put(bytes, i * 16 + 8, bad_timestamp && i == 70 ? 1 : 1000000000ULL + i / 10, 8);
      }
      changed = change_on_trigger;
      if (change_clock) files[mapping.sound_path / "current_timestamp_clock"] = "monotonic";
      if (change_config) {
        files[mapping.feature_path / "sensor_acquisition_status"] = schedule("feature", "feature", false, "9");
        files[mapping.feature_path / "sensor_acquisition_mode"] = "feature";
      }
      if (change_version) files[mapping.feature_path / "sensor_acquisition_status"] =
          schedule("alternating", "alternating", false, "9");
      if (apply_pending_config) files[mapping.feature_path / "sensor_acquisition_status"] =
          schedule("feature", "feature");
      condition.notify_all();
      trigger_inflight.store(false);
      if (trigger_eintr) return Error{"EINTR", "injected ambiguous trigger", EINTR};
      return std::nullopt;
    }
    std::lock_guard<std::mutex> lock(mutex);
    writes.emplace_back(path, value);
    if (path == mapping.sound_path / "buffer/enable" && value == "0" && trigger_inflight.load())
      premature_cleanup = true;
    if (disable_unconfirmed && trigger_count && path == mapping.sound_path / "buffer/enable" && value == "0")
      return std::nullopt;
    if (cleanup_failure && path == mapping.sound_path / "buffer/enable" && value == "0")
      return Error{"cleanup_failed", "injected cleanup failure"};
    files[path] = value;
    if (path == mapping.sound_path / "buffer/enable" && value == "1") {
      bytes.clear();
      position = 0;
      if (enable_eintr) return Error{"EINTR", "injected ambiguous buffer enable", EINTR};
    }
    return std::nullopt;
  }
  // 返回 names() 的模拟字段基本名列表，例如 "in_timestamp"；设备路径参数在这个夹具中不参与选择。
  Result<std::vector<std::string>> scan_channels(const fs::path &) override { return {names(), std::nullopt}; }
  // 返回本夹具的 "test-generation" 或 "new-generation"；不要求符合生产多行指纹格式，仅验证前后身份比较。
  Result<std::string> identity(const DeviceMapping &) override {
    std::lock_guard<std::mutex> lock(mutex);
    return {changed ? "new-generation" : "test-generation", std::nullopt};
  }
  std::optional<Error> acquire(const DeviceMapping &) override {
    owned = true;
    if (acquire_failure) return Error{"device_busy", "injected partial acquire failure"};
    return std::nullopt;
  }
  void release() noexcept override { ++releases; owned = false; }
  std::optional<Error> open_stream(const fs::path &) override { opened = true; return std::nullopt; }
  Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum) override {
    std::unique_lock<std::mutex> lock(mutex);
    if (stream_exception && reads_of_stream_++ > 0)
      throw std::runtime_error("injected stream exception");
    if (complete_after_empty && writer_waiting && !release_trigger) {
      // 固定“已得到空读，生产者才发布数据”的顺序，再让完成标志可见。
      release_trigger = true;
      condition.notify_all();
      condition.wait(lock, [&] { return trigger_count == 1; });
      lock.unlock();
      std::this_thread::sleep_for(std::chrono::milliseconds{2});
      return {std::vector<std::uint8_t>{}, std::nullopt};
    }
    const auto size = std::min({bytes.size() - position, chunk, maximum});
    std::vector<std::uint8_t> result(bytes.begin() + position, bytes.begin() + position + size);
    position += size;
    return {std::move(result), std::nullopt};
  }
  std::optional<Error> wait_stream(std::chrono::milliseconds) override {
    std::this_thread::sleep_for(std::chrono::microseconds{100});
    return std::nullopt; // Deliberately no readiness signal; timeout-drain must still consume.
  }
  void close_stream() noexcept override {
    if (trigger_inflight.load()) premature_cleanup = true;
    opened = false;
  }
private:
  unsigned reads_of_stream_ = 0;
};

SoundCaptureOutcome capture(FakeSoundIo &io, std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
  const std::atomic<bool> stopped{false};
  return capture_sound(io.mapping, "revision", "generation", "operation", stopped, &io, timeout);
}

void capture_tests() {
  FakeSoundIo io;
  auto result = capture(io);
  check(result.batch && !result.report.error && !result.report.cleanup_required, "valid fake capture failed");
  check(result.batch->samples.size() == 4096 && result.batch->samples.front() == -2048 &&
        result.batch->samples.back() == 2047 && result.batch->device_generation == "generation",
        "sound samples/generation were not preserved");
  check(io.trigger_count == 1 && !io.opened, "trigger repeat or leaked stream");
  for (const auto &write : io.writes)
    check(write.first.parent_path() == io.mapping.sound_path / "buffer" ||
          write.first.parent_path() == io.mapping.sound_path / "scan_elements" ||
          write.first == io.mapping.feature_path / "sensor_sound_capture",
          "sound task wrote a scheduler or another route setting");
  for (const auto &write : io.writes)
    check(write.second == "1" || write.first == io.mapping.sound_path / "buffer/enable" ||
          (write.first == io.mapping.sound_path / "buffer/length" && write.second == "8192"),
          "session wrote an obsolete setting during rollback");
  check(io.files.at(io.mapping.sound_path / "buffer/enable") == "0" &&
        io.files.at(io.mapping.sound_path / "buffer/length") == "8192" &&
        io.files.at(io.mapping.sound_path / "buffer/watermark") == "1",
        "session did not leave the disabled sound baseline");
  for (const auto &name : io.names())
    check(io.files.at(io.mapping.sound_path / "scan_elements" / (name + "_en")) == "1",
          "sound scan settings were rolled back");
  check(io.reads.at(io.mapping.sound_path / "buffer/length") == 1 &&
        io.reads.at(io.mapping.sound_path / "buffer/watermark") == 1 && io.releases == 1 && !io.owned,
        "obsolete setting snapshots or leaked device ownership");
  const auto second = capture(io);
  check(second.batch && io.trigger_count == 2 && io.releases == 2 && !io.owned && !io.opened,
        "second capture could not reuse the disabled baseline");
  check(result.report.succeeded() && result.report.before_state && result.report.after_state &&
        result.report.before_state->state.route == "raw" && result.batch->quality.captures == 8 &&
        !result.report.started_at.empty() && !result.report.finished_at.empty(), "shared operation report incomplete");

  FakeSoundIo wrapping;
  wrapping.captures = std::numeric_limits<std::uint32_t>::max();
  wrapping.files[wrapping.mapping.sound_path / "sound_capture_status"] = wrapping.status(0);
  check(capture(wrapping).batch != nullptr, "capture counter wrap rejected");

  FakeSoundIo late;
  late.complete_after_empty = true;
  result = capture(late);
  check(result.batch && !result.report.error && result.batch->samples.size() == 4096 && late.trigger_count == 1,
        "completion arriving after an empty read discarded the final batch");

  for (unsigned scenario = 0; scenario < 8; ++scenario) {
    FakeSoundIo bad;
    if (scenario == 0) bad.sample_count = 4095;
    if (scenario == 1) bad.sample_count = 4097;
    if (scenario == 2) bad.partial = true;
    if (scenario == 3) bad.bad_sequence = true;
    if (scenario == 4) bad.bad_timestamp = true;
    if (scenario == 5) bad.bad_quality = true;
    if (scenario == 6) bad.trigger_eintr = true;
    if (scenario == 7) bad.cleanup_failure = true;
    const auto failed = capture(bad);
    check(failed.report.error && !failed.batch && bad.trigger_count == 1 && !bad.opened,
          "invalid/uncertain sound became a success or trigger repeated");
    if (scenario == 6) check(failed.report.error->code == "EINTR", "ambiguous trigger errno lost");
    if (scenario == 7) check(failed.report.cleanup_required && !failed.report.cleanup_errors.empty(),
                              "cleanup failure not quarantined");
    else check(!failed.report.cleanup_required, "normal validation failure unexpectedly prevented cleanup");
  }
  FakeSoundIo active;
  active.files[active.mapping.raw_path / "buffer/enable"] = "1";
  active.files[active.mapping.feature_path / "buffer/enable"] = "1";
  // 直接采集不依赖其他路线的启用状态或 raw_active 读回。
  active.files.erase(active.mapping.raw_path / "raw_active");
  result = capture(active);
  check(result.batch && active.trigger_count == 1 &&
        active.files.at(active.mapping.raw_path / "buffer/enable") == "1" &&
        active.files.at(active.mapping.feature_path / "buffer/enable") == "1",
        "independent feature/raw consumers blocked or modified");

  FakeSoundIo active_sound;
  active_sound.files[active_sound.mapping.sound_path / "buffer/enable"] = "1";
  result = capture(active_sound);
  check(result.report.error && result.report.error->code == "external_buffer_active" && active_sound.writes.empty(),
        "external buffer was taken over");

  FakeSoundIo changed;
  changed.change_on_trigger = true;
  result = capture(changed);
  check(result.report.error && result.report.cleanup_required && !result.batch,
        "replacement accepted or cleanup attempted to replacement");
  check(changed.files.at(changed.mapping.sound_path / "buffer/enable") == "1",
        "replacement was modified during cleanup");

  FakeSoundIo slow;
  slow.delay_ms = 20;
  result = capture(slow, std::chrono::milliseconds{1});
  check(result.report.error && result.report.error->code == "sound_capture_timeout" && slow.trigger_count == 1 &&
        !slow.opened && !result.report.cleanup_required, "timeout retriggered or skipped join/cleanup");

  FakeSoundIo stopped;
  const std::atomic<bool> stop{true};
  result = capture_sound(stopped.mapping, "r", "g", "o", stop, &stopped);
  check(result.report.error && result.report.error->code == "service_stopping" && stopped.writes.empty(),
        "stopped service triggered hardware");

  FakeSoundIo clock;
  clock.change_clock = true;
  result = capture(clock);
  check(result.report.error && result.report.error->code == "capture_context_changed" && !result.batch,
        "changed timestamp clock accepted");

  FakeSoundIo unknown_clock;
  unknown_clock.files.erase(unknown_clock.mapping.sound_path / "current_timestamp_clock");
  result = capture(unknown_clock);
  check(result.batch && result.batch->source_clock == "unknown", "missing clock falsely claimed UTC or rejected");

  FakeSoundIo unconfirmed;
  unconfirmed.disable_unconfirmed = true;
  result = capture(unconfirmed);
  check(result.report.error && result.report.cleanup_required && !result.batch, "unconfirmed buffer stop accepted");
  check(unconfirmed.files.at(unconfirmed.mapping.sound_path / "buffer/length") == "8192",
        "baseline changed while buffer stop unconfirmed");

  FakeSoundIo config;
  config.change_config = true;
  result = capture(config);
  check(result.report.error && result.report.error->code == "capture_context_changed" && !result.batch &&
        config.files.at(config.mapping.feature_path / "sensor_acquisition_mode") == "feature" &&
        !result.report.cleanup_required, "external mode change accepted or overwritten during cleanup");
  FakeSoundIo version;
  version.change_version = true;
  result = capture(version);
  check(result.report.error && result.report.error->code == "capture_context_changed" && !result.batch,
        "configuration version change accepted because mode text stayed the same");

  FakeSoundIo active_raw;
  active_raw.files[active_raw.mapping.raw_path / "raw_active"] = "1";
  active_raw.files[active_raw.mapping.feature_path / "sensor_acquisition_status"] =
      FakeSoundIo::schedule("feature", "raw", true);
  active_raw.apply_pending_config = true;
  result = capture(active_raw);
  check(result.batch && active_raw.trigger_count == 1, "driver-owned manual raw window blocked sound submission");

  for (unsigned scenario = 0; scenario < 6; ++scenario) {
    FakeSoundIo blocked;
    if (scenario == 0) blocked.files[blocked.mapping.feature_path / "sensor_alternating_sound_en"] = "1";
    if (scenario == 1) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] =
        FakeSoundIo::schedule("sound", "sound");
    if (scenario == 2) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] =
        FakeSoundIo::schedule("feature", "sound", true);
    if (scenario == 3) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] =
        FakeSoundIo::schedule("alternating", "raw", true);
    if (scenario == 4) blocked.files.erase(blocked.mapping.feature_path / "sensor_acquisition_status");
    if (scenario == 5) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] = "route=raw";
    result = capture(blocked);
    check(result.report.error && !result.batch && blocked.writes.empty() && !result.report.cleanup_required &&
          blocked.trigger_count == 0, "unsafe/unknown scheduler state still mutated device");
    if (scenario < 3) check(result.report.error->code == "automatic_sound_active", "automatic sound conflict misclassified");
  }
  auto valid_state = FakeSoundIo::schedule();
  check(parse_acquisition_state(valid_state).data.has_value(), "valid scheduler state rejected");
  check(parse_acquisition_state(FakeSoundIo::schedule("raw", "raw", false,
        "18446744073709551615")).data.has_value(), "uint64 configuration version rejected");
  // before/after 是状态行内的替换文本，如 "busy=1" / "busy=2"；用于有意构造非法驱动读回。
  const auto with_value = [&](const std::string &before, const std::string &after) {
    auto text = valid_state;
    text.replace(text.find(before), before.size(), after);
    return text;
  };
  for (const auto &invalid : {with_value("busy=1", "busy=2"),
      with_value("connection=ready", "connection=unknown"),
      with_value("route=raw", "route=continuous"),
      with_value("config_version=8", "config_version=8junk"),
      with_value("config_version=8", "config_version=-1"),
      with_value("config_pending=0", "config_pending=1"),
      FakeSoundIo::schedule("raw", "raw", false, "18446744073709551616")})
    check(!parse_acquisition_state(invalid), "invalid scheduler enum/number/consistency accepted");
  for (const auto &invalid : {valid_state + " busy=1", valid_state + " invalid-token",
      std::string("connection=ready"), valid_state + " config_version=-1"})
    check(!parse_acquisition_state(invalid), "malformed scheduler state accepted");
}

void cleanup_tests() {
  for (unsigned scenario = 0; scenario < 7; ++scenario) {
    FakeSoundIo io;
    if (scenario == 0) io.acquire_failure = true;
    if (scenario == 1) io.configure_exception = true;
    if (scenario == 2) io.enable_eintr = true;
    if (scenario == 3) { io.stream_exception = true; io.delay_ms = 20; }
    if (scenario == 4) io.cleanup_exception = true;
    if (scenario == 5) { io.trigger_eintr = true; io.cleanup_failure = true; }
    if (scenario == 6) { io.configure_exception = true; io.cleanup_failure = true; }
    const auto result = capture(io);
    check(result.report.error && !result.batch && !io.opened && !io.owned && io.releases == 1 &&
          !io.premature_cleanup && !io.trigger_inflight.load(),
          "exception path leaked resources or cleaned up an in-flight trigger");
    check(result.report.cleanup_required == (scenario >= 4), "cleanup uncertainty was lost or fabricated");
    if (scenario == 2 || scenario == 5)
      check(result.report.error->code == "EINTR", "cleanup failure replaced the original ambiguous write error");
    if (scenario == 6)
      check(result.report.error->code == "operation_failed" && !result.report.cleanup_errors.empty(),
            "preparation exception lost its cleanup evidence");
  }
  FakeSoundIo stopping_io;
  std::atomic<bool> stopping{false};
  stopping_io.stop_on_trigger = &stopping;
  stopping_io.delay_ms = 20;
  const auto result = capture_sound(stopping_io.mapping, "r", "g", "o", stopping, &stopping_io);
  check(result.report.error && result.report.error->code == "service_stopping" && stopping_io.trigger_count == 1 &&
        !stopping_io.premature_cleanup && !stopping_io.owned && !stopping_io.opened && !result.report.cleanup_required,
        "stop during trigger skipped drain/join/baseline cleanup");
}

// 消费阶段只需一个流桩和触发函数，无需实现 sysfs、设备发现或协作锁。
class MemoryStream : public IioStream {
public:
  std::vector<std::uint8_t> bytes;
  std::mutex mutex;
  std::size_t position = 0;
  std::optional<Error> open_stream(const fs::path &) override { return std::nullopt; }
  std::optional<Error> wait_stream(std::chrono::milliseconds) override { return std::nullopt; }
  Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum) override {
    std::lock_guard<std::mutex> lock(mutex);
    const auto size = std::min({bytes.size() - position, maximum, std::size_t{127}});
    std::vector<std::uint8_t> part(bytes.begin() + position, bytes.begin() + position + size);
    position += size;
    return {std::move(part), std::nullopt};
  }
  void close_stream() noexcept override {}
};

void stream_interface_test() {
  const auto layout = make_scan_layout({{"in_count0_sound", 0, "le:s32/32>>0"},
      {"in_count1_packet_sequence", 1, "le:u16/16>>0"}, {"in_count2_sample_index", 2, "le:u16/16>>0"},
      {"in_timestamp", 3, "le:s64/64>>0"}});
  check(layout.data.has_value(), "stream fixture layout invalid");
  MemoryStream stream;
  const std::atomic<bool> stopped{false};
  unsigned triggers = 0;
  const auto result = consume_sound_stream(stream, {*layout.data, stopped,
      std::chrono::steady_clock::now() + std::chrono::seconds{5}, [&]() -> std::optional<Error> {
        std::lock_guard<std::mutex> lock(stream.mutex);
        ++triggers;
        stream.bytes.resize(4096 * 16);
        for (std::size_t index = 0; index < 4096; ++index) {
          put(stream.bytes, index * 16, 42, 4);
          put(stream.bytes, index * 16 + 4, index / 64, 2);
          put(stream.bytes, index * 16 + 6, index % 64, 2);
          put(stream.bytes, index * 16 + 8, 1000 + index, 8);
        }
        return std::nullopt;
      }});
  check(result && result.data->values.size() == 4096 && result.data->values.front() == 42 &&
        result.data->first_timestamp_ns == 1000 && result.data->last_timestamp_ns == 5095 &&
        triggers == 1, "isolated stream consumer lost samples or retriggered");
}

void native_guard_test() {
  char pattern[] = "/tmp/edgesense-native-sound-XXXXXX";
  const auto folder = ::mkdtemp(pattern);
  check(folder != nullptr, "temporary fixture creation failed");
  const fs::path root(folder);
  struct Cleanup { fs::path path; ~Cleanup() { std::error_code error; fs::remove_all(path, error); } } cleanup{root};
  DeviceMapping mapping;
  mapping.parent = (root / "serial0-0").string();
  mapping.model = "xyzs";
  mapping.feature_path = fs::path(mapping.parent) / "iio:device999997";
  mapping.sound_path = fs::path(mapping.parent) / "iio:device999998";
  // value 是临时文件内容，如 name 节点的 "ssf_mems_xyzs" 或 dev 节点的 "1:3"；不触及真实设备。
  const auto write_file = [](const fs::path &path, const std::string &value) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << value << '\n';
  };
  write_file(mapping.feature_path / "name", "ssf_mems_xyzs");
  write_file(mapping.sound_path / "name", "ssf_mems_xyzs_sound");
  write_file(mapping.feature_path / "sensor_acquisition_mode", "alternating");
  write_file(mapping.sound_path / "dev", "1:3");
  check(::mkfifo((mapping.feature_path / "sensor_sound_capture").c_str(), 0200) == 0,
        "trigger trap fixture creation failed");
  const std::atomic<bool> stopped{false};
  const auto result = capture_sound(mapping, "r", "g", "op", stopped);
  check(result.report.error && result.report.error->code == "invalid_iio_device" && !result.report.before_state && !result.report.after_state, "production accepted ordinary sysfs fixture as real character device");
  std::string mode; // 从临时 sensor_acquisition_mode 读回的文本，预期 "alternating"；用于验证预检失败没有修改模式。
  std::ifstream(mapping.feature_path / "sensor_acquisition_mode") >> mode;
  check(mode == "alternating", "character-device preflight failure modified sysfs fixture");
}
} // namespace

int main() {
  try {
    scan_tests();
    capture_tests();
    cleanup_tests();
    stream_interface_test();
    native_guard_test();
    std::cout << checks << " scan/sound checks passed (synthetic IO only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
