#include "sensor/sensor.hpp"
#include "sensor/waveform.hpp"
#include "sensor/scan.hpp"
#include "sensor/iio.hpp"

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
  check(decoded && std::get<std::int64_t>(decoded.data->at("sample")) == -1 && std::get<std::uint64_t>(decoded.data->at("sequence")) == 1234 &&
    std::get<std::int64_t>(decoded.data->at("in_timestamp")) == std::numeric_limits<std::int64_t>::min(),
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
      {"z", 2, "le:s16/16"}, {"packet", 3, "le:u32/32"}, {"index", 4, "le:u16/16"},
      {"batch_id", 5, "le:u64/64"}, {"source", 6, "le:u8/8"},
      {"in_timestamp", 7, "le:s64/64"}}).data->record_size_bytes == 40, "raw layout failed");
  auto unsigned64 = make_scan_layout({{"u", 0, "le:u64/64"}});
  std::vector<std::uint8_t> full(8, 0xff);
  const auto decoded_u64 = decode_scan_record(*unsigned64.data, full.data(), 8);
  check(decoded_u64 && std::get<std::uint64_t>(decoded_u64.data->at("u")) ==
        std::numeric_limits<std::uint64_t>::max(), "full unsigned scan value was narrowed");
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

class FakeWaveformIo : public IioDeviceIo {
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
  std::uint64_t batch_id = 7;
  bool stale_manual_result = false;
  bool mixed_batch = false;
  bool automatic_source = false;
  bool wrong_result_id = false;

  const DeviceRole role;
  const fs::path &endpoint;
  const std::string trigger;
  const std::string status_file;
  const std::string manual_status_file;
  std::size_t expected_samples = 4096;
  std::uint32_t rate_millihz = 16000000;
  bool unsupported_raw = false;
  bool change_scale = false;
  bool change_rate = false;
  int initial_rate_error = 0;
  int final_rate_error = 0;

  explicit FakeWaveformIo(DeviceRole route = DeviceRole::sound)
      : role(route), endpoint(role_path(mapping, route)), trigger(std::string("sensor_") + device_role_name(route) + "_capture"),
        status_file(std::string(device_role_name(route)) + "_capture_status"),
        manual_status_file(std::string(device_role_name(route)) + "_manual_capture_status") {
    for (const auto *path : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path})
      files[*path / "buffer/enable"] = "0";
    files[mapping.feature_path / "sensor_online"] = "1";
    files[mapping.feature_path / "sensor_acquisition_mode"] = "alternating";
    files[mapping.feature_path / "sensor_acquisition_status"] = schedule();
    files[mapping.feature_path / "sensor_alternating_sound_en"] = "0";
    files[mapping.feature_path / "sensor_alternating_raw_en"] = "0";
    files[endpoint / "buffer/length"] = "64";
    files[endpoint / "buffer/watermark"] = "8";
    files[endpoint / "current_timestamp_clock"] = "realtime";
    if (role == DeviceRole::raw) {
      expected_samples = sample_count = 1024;
      rate_millihz = 533340;
      files[mapping.feature_path / "sensor_raw_batch_samples"] = "1024";
      files[mapping.feature_path / "sensor_raw_batch_samples_available"] = "1024 2048 4096 8192 16384 32768";
      files[mapping.feature_path / "sensor_baudrate"] = "128000";
      files[mapping.feature_path / "sensor_sampling_frequency"] = "533.34";
      files[endpoint / "in_accel_x_scale"] = "0.004788403";
      files[endpoint / "in_accel_y_scale"] = "0.004788403";
      files[endpoint / "in_accel_z_scale"] = "0.004788403";
      chunk = 262143;
    } else {
      files[endpoint / "sampling_frequency"] = "16000";
      files[endpoint / "sound_batch_samples"] = "4096";
    }
    files[endpoint / status_file] = status(0);
    files[endpoint / manual_status_file] = status(0);
    unsigned index = 0;
    for (const auto &[name, scan_type] : fields()) {
      files[endpoint / "scan_elements" / (name + "_en")] = "0";
      files[endpoint / "scan_elements" / (name + "_index")] = std::to_string(index++);
      files[endpoint / "scan_elements" / (name + "_type")] = scan_type;
    }
  }

  std::vector<std::pair<std::string, std::string>> fields() const {
    if (role == DeviceRole::raw)
      return {{"in_accel_x", "le:s16/16>>0"}, {"in_accel_y", "le:s16/16>>0"}, {"in_accel_z", "le:s16/16>>0"},
        {"in_count0_packet_sequence", "le:u32/32>>0"}, {"in_count1_sample_index", "le:u16/16>>0"},
        {"in_count2_batch_id", "le:u64/64>>0"}, {"in_count3_source", "le:u8/8>>0"}, {"in_timestamp", "le:s64/64>>0"}};
    return {{"in_count0_sound", "le:s32/32>>0"}, {"in_count1_packet_sequence", "le:u16/16>>0"},
        {"in_count2_sample_index", "le:u16/16>>0"}, {"in_count3_batch_id", "le:u64/64>>0"},
        {"in_count4_source", "le:u8/8>>0"}, {"in_timestamp", "le:s64/64>>0"}};
  }
  std::vector<std::string> names() const {
    std::vector<std::string> names;
    for (const auto &field : fields()) names.push_back(field.first);
    return names;
  }
  // requested/applied 是模式文本，如 "alternating"/"raw"；version 是无符号十进制文本，如 "8"；返回完整模拟调度状态行。
  // 测试也会故意传入边界或非法文本验证解析器，不表示生产允许这些值。
  static std::string schedule(const std::string &requested = "alternating",
      const std::string &applied = "alternating", bool pending = false,
      const std::string &version = "8") {
    return "connection=ready route=raw busy=1 manual_active=1 manual_pending=0 idle_reason=none "
      "requested_mode=" + requested + " applied_mode=" + applied +
      " config_version=" + version + " applied_config_version=" + (pending ? "6" : version) +
      " config_pending=" + (pending ? "1" : "0") + " feature_valid=1";
  }
  // 返回完整模拟声音状态，例前缀 "active=0 packets=64"；后接所有质量/完成计数字段，不能只传此示例前缀给解析器。
  std::string status(unsigned packets) const {
    return "active_id=0 id=" + std::to_string(batch_id) +
      " source=2 expected_samples=" + std::to_string(expected_samples) +
      " published_samples=" + std::to_string(expected_samples) +
      " sampling_rate_millihz=" + std::to_string(rate_millihz) + " packets=" +
      std::to_string(packets) + " sequence_gaps=" + (bad_quality ? "1" : "0") +
      " crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=40 error=0";
  }
  // 返回 files 中的模拟文本，如 "0"；特定用例可注入 malformed 文本或读取错误，用来验证拒绝路径。
  Result<std::string> read_text(const fs::path &path) override {
    std::lock_guard<std::mutex> lock(mutex);
    ++reads[path];
    if (path == mapping.feature_path / "sensor_sampling_frequency") {
      const int error = trigger_count ? final_rate_error : initial_rate_error;
      if (error) return io_failure<std::string>("injected rate read failure", error);
    }
    if (configure_exception && path == endpoint / "scan_elements/in_count0_sound_type")
      throw std::runtime_error("injected configuration read exception");
    if (cleanup_exception && trigger_count && path == endpoint / "buffer/enable" && files.at(path) == "0")
      throw std::runtime_error("injected cleanup read exception");
    const auto found = files.find(path);
    if (found == files.end()) return {std::nullopt, Error{"ENOENT", "missing test attribute", ENOENT}};
    return {found->second, std::nullopt};
  }
  // value 是被测采集器写来的文本，如 "1"（启用/触发）；只在模拟容器记录，不写实际硬件。
  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    if (path == mapping.feature_path / trigger) {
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
      if (unsupported_raw) {
        trigger_inflight.store(false);
        return Error{"io_error", "injected driver limitation", EOPNOTSUPP};
      }
      ++batch_id;
      if (change_rate) {
        rate_millihz = 1333350;
        files[mapping.feature_path / "sensor_sampling_frequency"] = "1333.35";
      }
      files[endpoint / status_file] = status(static_cast<unsigned>(expected_samples / 64));
      if (!stale_manual_result) files[endpoint / manual_status_file] = files.at(endpoint / status_file);
      const auto record_size = role == DeviceRole::raw ? 40u : 32u;
      bytes.resize(sample_count * record_size + (partial ? 1 : 0));
      for (std::size_t i = 0; i < sample_count; ++i) {
        const auto offset = i * record_size;
        const auto packet = bad_sequence && i == 70 ? 0 : i / 64;
        const auto identity = batch_id + (wrong_result_id || (mixed_batch && i == 70) ? 1 : 0);
        const auto timestamp = bad_timestamp && i == 70 ? 1 : 1000000000ULL + i / 10;
        if (role == DeviceRole::raw) {
          put(bytes, offset, static_cast<std::uint16_t>(-32768), 2);
          put(bytes, offset + 2, 123, 2);
          put(bytes, offset + 4, 32767, 2);
          put(bytes, offset + 8, packet, 4);
          put(bytes, offset + 12, i % 64, 2);
          put(bytes, offset + 16, identity, 8);
          put(bytes, offset + 24, automatic_source ? 1 : 2, 1);
          put(bytes, offset + 32, timestamp, 8);
        } else {
          put(bytes, offset, static_cast<std::uint32_t>(static_cast<std::int32_t>(i) - 2048), 4);
          put(bytes, offset + 4, packet, 2);
          put(bytes, offset + 6, i % 64, 2);
          put(bytes, offset + 8, identity, 8);
          put(bytes, offset + 16, automatic_source ? 1 : 2, 1);
          put(bytes, offset + 24, timestamp, 8);
        }
      }
      if (change_scale) files[endpoint / "in_accel_x_scale"] = "0.01";
      changed = change_on_trigger;
      if (change_clock) files[endpoint / "current_timestamp_clock"] = "monotonic";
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
    if (path == endpoint / "buffer/enable" && value == "0" && trigger_inflight.load())
      premature_cleanup = true;
    if (disable_unconfirmed && trigger_count && path == endpoint / "buffer/enable" && value == "0")
      return std::nullopt;
    if (cleanup_failure && path == endpoint / "buffer/enable" && value == "0")
      return Error{"cleanup_failed", "injected cleanup failure"};
    files[path] = value;
    if (path == endpoint / "buffer/enable" && value == "1") {
      bytes.clear();
      position = 0;
      if (enable_eintr) return Error{"EINTR", "injected ambiguous buffer enable", EINTR};
    }
    return std::nullopt;
  }
  // 返回 names() 的模拟字段基本名列表，例如 "in_timestamp"；设备路径参数在这个夹具中不参与选择。
  Result<std::vector<std::string>> scan_channels(const fs::path &) override { return {names(), std::nullopt}; }
  // 返回本夹具的 "test-generation" 或 "new-generation"；不要求符合生产多行指纹格式，仅验证前后身份比较。
  Result<std::string> stream_identity(const DeviceMapping &) override {
    std::lock_guard<std::mutex> lock(mutex);
    return {changed ? "new-generation" : "test-generation", std::nullopt};
  }
  std::optional<Error> acquire(const DeviceMapping &, const std::string &) override {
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

DeviceOperation capture_task(DeviceRole role, const std::string &value) {
  DeviceOperation task;
  task.id = "operation";
  task.report.route = role;
  task.request.requested_value = value;
  task.request.expected_revision = "revision";
  task.request.expected_device_generation = "generation";
  return task;
}

WaveformCaptureOutcome capture(FakeWaveformIo &io, std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
  const std::atomic<bool> stopped{false};
  return capture_waveform(io, io.mapping, capture_task(DeviceRole::sound, "1"), stopped, {}, {}, timeout);
}

void capture_in_off_mode() {
  FakeWaveformIo io;
  const auto control = io.mapping.feature_path;
  io.files[control / "sensor_acquisition_mode"] = "off";
  io.files[control / "sensor_acquisition_status"] =
      "connection=ready route=none busy=0 manual_active=0 manual_pending=0 idle_reason=off "
      "requested_mode=off applied_mode=off config_version=9 applied_config_version=9 config_pending=0 feature_valid=1";
  io.files.erase(control / "sensor_alternating_sound_en");
  const auto result = capture(io);

  check(result.report.succeeded() && result.batch && std::get<SoundSamples>(result.batch->samples).size() == 4096 &&
        io.trigger_count == 1, "off mode did not permit one complete sound capture");
  check(result.report.before_state && result.report.after_state &&
        result.report.before_state->state.applied_mode == "off" &&
        result.report.after_state->state.applied_mode == "off" &&
        result.report.after_state->state.route == "none", "off state was lost from the capture report");
  check(io.files.at(control / "sensor_acquisition_mode") == "off" &&
        io.files.at(io.mapping.sound_path / "buffer/enable") == "0" && !io.opened && !io.owned,
        "off capture changed the automatic mode or leaked the sound buffer");
}

void vibration_capture_tests() {
  const std::atomic<bool> stopped{false};
  const auto collect = [&](FakeWaveformIo &io, const std::string &value) {
    return capture_waveform(io, io.mapping, capture_task(DeviceRole::raw, value), stopped);
  };
  for (const auto count : {1024u, 2048u, 4096u, 8192u, 16384u, 32768u}) {
    FakeWaveformIo io(DeviceRole::raw);
    io.expected_samples = io.sample_count = count;
    std::vector<std::chrono::milliseconds> budgets;
    const auto result = capture_waveform(io, io.mapping,
        capture_task(DeviceRole::raw, count == 1024 ? "default" : std::to_string(count)), stopped, {},
        [&](auto deadline) { budgets.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now())); });
    check(result.report.succeeded() && result.batch && io.trigger_count == 1, "valid vibration batch failed");
    const auto &raw = std::get<VibrationSamples>(result.batch->samples);
    check(raw.counts.size() == count && raw.counts.back() == std::array<std::int16_t, 3>{-32768, 123, 32767} &&
          raw.scales[0] == 0.004788403 && result.batch->sample_rate_hz == 533.34 &&
          result.batch->quality.packets == count / 64, "vibration payload or metadata lost");
    check(std::find(io.writes.begin(), io.writes.end(),
          std::pair{io.mapping.feature_path / "sensor_raw_capture", std::to_string(count)}) != io.writes.end() &&
          io.files.at(io.endpoint / "buffer/length") == std::to_string(count) &&
          io.files.at(io.endpoint / "buffer/enable") == "0", "vibration did not pin count or clean its own buffer");
    check(!io.reads.count(io.mapping.feature_path / "sensor_baudrate") && budgets.size() == 2 &&
          budgets.front() > std::chrono::seconds{100}, "preparation lacked a deadline or probed the live baud rate");
    if (count == 32768) {
      check(budgets.back() > std::chrono::minutes{15}, "long vibration budget did not cover the slowest UART rate");
      std::vector<ScanFieldSpec> fields;
      for (const auto &[name, encoding] : io.fields())
        fields.push_back({name, static_cast<unsigned>(fields.size()), encoding});
      const auto layout = make_scan_layout(std::move(fields));
      check(layout && layout.data->record_size_bytes == 40 && io.bytes.size() == 32768u * 40u,
            "max vibration scan layout has the wrong size");
      ScanStreamDecoder decoder(*layout.data, 32768);
      const auto decoded = decoder.feed(io.bytes.data(), io.bytes.size());
      check(decoded && decoded.data->size() == 32768 && !decoder.finish(), "decoder rejected a 1.25 MiB vibration batch");
    }
  }

  FakeWaveformIo fixed(DeviceRole::raw);
  fixed.mapping.model = "xyz";
  fixed.files[fixed.mapping.feature_path / "sensor_raw_batch_samples_available"] = "1024";
  check(collect(fixed, "4096").report.error->code == "unsupported_raw_parameters" && !fixed.trigger_count,
        "XYZ accepted a count absent from the driver list");
  const auto xyz = collect(fixed, "default");
  check(xyz.report.succeeded() && xyz.batch && std::get<VibrationSamples>(xyz.batch->samples).counts.size() == 1024,
        "XYZ failed to capture its default 1024 samples");

  for (const auto *expected : {"invalid_raw_samples", "invalid_raw_batch_identity", "invalid_raw_quality",
                              "capture_context_changed", "raw_capture_not_supported"}) {
    FakeWaveformIo io(DeviceRole::raw);
    const std::string code(expected);
    io.bad_sequence = code == "invalid_raw_samples";
    io.mixed_batch = code == "invalid_raw_batch_identity";
    io.bad_quality = code == "invalid_raw_quality";
    io.change_scale = code == "capture_context_changed";
    io.unsupported_raw = code == "raw_capture_not_supported";
    const auto out = collect(io, "1024");
    check(out.report.error && out.report.error->code == code && !out.batch && !out.report.cleanup_required,
          "invalid vibration accepted or mislabeled");
    if (io.unsupported_raw) check(out.report.error->system_errno == EOPNOTSUPP, "driver errno was discarded");
  }
  FakeWaveformIo invalid_scale(DeviceRole::raw);
  invalid_scale.files[invalid_scale.endpoint / "in_accel_y_scale"] = "0";
  check(collect(invalid_scale, "1024").report.error->code == "invalid_raw_scale" && !invalid_scale.trigger_count,
        "invalid acceleration scale reached trigger");
  FakeWaveformIo changed_rate(DeviceRole::raw);
  changed_rate.change_rate = true;
  check(collect(changed_rate, "1024").report.error->code == "capture_context_changed", "changed rate accepted");
  for (const int number : {ENODATA, ENODEV, EBUSY, EACCES, EIO}) {
    FakeWaveformIo before(DeviceRole::raw);
    before.initial_rate_error = number;
    bool preparation_announced = false;
    const auto rejected = capture_waveform(before, before.mapping, capture_task(DeviceRole::raw, "1024"), stopped, {},
        [&](auto) { preparation_announced = before.reads.empty(); });
    check(preparation_announced && rejected.report.error && rejected.report.error->system_errno == number &&
          !rejected.batch && before.writes.empty(), "initial rate error caused buffer configuration or lost errno");
    FakeWaveformIo after(DeviceRole::raw);
    after.final_rate_error = number;
    const auto failed = collect(after, "1024");
    check(failed.report.error && failed.report.error->system_errno == number && !failed.batch && after.trigger_count == 1 &&
          after.files.at(after.endpoint / "buffer/enable") == "0", "final rate error produced a batch or leaked its buffer");
  }
  FakeWaveformIo busy(DeviceRole::raw);
  busy.files[busy.endpoint / busy.manual_status_file] = busy.status(0).replace(0, 11, "active_id=9");
  const auto rejected = collect(busy, "1024");
  check(rejected.report.error && rejected.report.error->code == "device_busy" && busy.writes.empty(),
        "manual capture contention modified scan elements");
  FakeWaveformIo automatic(DeviceRole::raw);
  automatic.files[automatic.mapping.feature_path / "sensor_alternating_raw_en"] = "1";
  check(collect(automatic, "1024").report.error->code == "automatic_raw_active" && automatic.writes.empty(),
        "automatic vibration stream was taken over");
}

void capture_tests() {
  FakeWaveformIo io;
  auto result = capture(io);
  check(result.batch && !result.report.error && !result.report.cleanup_required, "valid fake capture failed");
  check(std::get<SoundSamples>(result.batch->samples).size() == 4096 && std::get<SoundSamples>(result.batch->samples).front() == -2048 &&
        std::get<SoundSamples>(result.batch->samples).back() == 2047 && result.batch->device_generation == "generation",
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
        result.report.before_state->state.route == "raw" && result.batch->quality.id == 8 &&
        !result.report.started_at.empty() && !result.report.finished_at.empty(), "shared operation report incomplete");

  FakeWaveformIo wide_id;
  wide_id.batch_id = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  wide_id.files[wide_id.mapping.sound_path / "sound_capture_status"] = wide_id.status(0);
  wide_id.files[wide_id.mapping.sound_path / "sound_manual_capture_status"] = wide_id.status(0);
  const auto wide_result = capture(wide_id);
  check(wide_result.batch && wide_result.batch->quality.id == 9223372036854775808ULL,
        "unsigned waveform identifier was narrowed");

  FakeWaveformIo stale;
  stale.stale_manual_result = true;
  const auto stale_result = capture(stale);
  check(!stale_result.batch && stale_result.report.error->code == "invalid_sound_quality",
        "recent automatic status masked a stale manual result");

  for (unsigned scenario = 0; scenario < 3; ++scenario) {
    FakeWaveformIo foreign;
    foreign.mixed_batch = scenario == 0;
    foreign.automatic_source = scenario == 1;
    foreign.wrong_result_id = scenario == 2;
    const auto rejected = capture(foreign);
    check(!rejected.batch && rejected.report.error &&
          rejected.report.error->code == (scenario == 2 ? "invalid_sound_quality" : "invalid_sound_batch_identity"),
          "published records were not bound to the driver's completed manual batch");
  }

  FakeWaveformIo late;
  late.complete_after_empty = true;
  result = capture(late);
  check(result.batch && !result.report.error && std::get<SoundSamples>(result.batch->samples).size() == 4096 && late.trigger_count == 1,
        "completion arriving after an empty read discarded the final batch");

  for (unsigned scenario = 0; scenario < 8; ++scenario) {
    FakeWaveformIo bad;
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
  FakeWaveformIo active;
  active.files[active.mapping.raw_path / "buffer/enable"] = "1";
  active.files[active.mapping.feature_path / "buffer/enable"] = "1";
  // 直接采集不依赖其他路线的启用状态或 raw_active 读回。
  active.files.erase(active.mapping.raw_path / "raw_active");
  result = capture(active);
  check(result.batch && active.trigger_count == 1 &&
        active.files.at(active.mapping.raw_path / "buffer/enable") == "1" &&
        active.files.at(active.mapping.feature_path / "buffer/enable") == "1",
        "independent feature/raw consumers blocked or modified");

  FakeWaveformIo active_sound;
  active_sound.files[active_sound.mapping.sound_path / "buffer/enable"] = "1";
  result = capture(active_sound);
  check(result.report.error && result.report.error->code == "external_buffer_active" && active_sound.writes.empty(),
        "external buffer was taken over");

  FakeWaveformIo changed;
  changed.change_on_trigger = true;
  result = capture(changed);
  check(result.report.error && result.report.cleanup_required && !result.batch,
        "replacement accepted or cleanup attempted to replacement");
  check(changed.files.at(changed.mapping.sound_path / "buffer/enable") == "1",
        "replacement was modified during cleanup");

  FakeWaveformIo slow;
  slow.delay_ms = 100;
  result = capture(slow, std::chrono::milliseconds{50});
  check(result.report.error && result.report.error->code == "capture_timeout" && slow.trigger_count == 1 &&
        !slow.opened && !result.report.cleanup_required, "timeout retriggered or skipped join/cleanup");

  FakeWaveformIo expired;
  result = capture(expired, std::chrono::milliseconds{0});
  check(result.report.error && result.report.error->code == "capture_timeout" && expired.trigger_count == 0 &&
        !expired.opened && !result.report.cleanup_required, "expired capture still triggered the device");

  FakeWaveformIo stopped;
  const std::atomic<bool> stop{true};
  result = capture_waveform(stopped, stopped.mapping, capture_task(DeviceRole::sound, "1"), stop);
  check(result.report.error && result.report.error->code == "service_stopping" && stopped.writes.empty(),
        "stopped service triggered hardware");

  FakeWaveformIo clock;
  clock.change_clock = true;
  result = capture(clock);
  check(result.report.error && result.report.error->code == "capture_context_changed" && !result.batch,
        "changed timestamp clock accepted");

  FakeWaveformIo unknown_clock;
  unknown_clock.files.erase(unknown_clock.mapping.sound_path / "current_timestamp_clock");
  result = capture(unknown_clock);
  check(result.batch && result.batch->source_clock == "unknown", "missing clock falsely claimed UTC or rejected");

  FakeWaveformIo unconfirmed;
  unconfirmed.disable_unconfirmed = true;
  result = capture(unconfirmed);
  check(result.report.error && result.report.cleanup_required && !result.batch, "unconfirmed buffer stop accepted");
  check(unconfirmed.files.at(unconfirmed.mapping.sound_path / "buffer/length") == "8192",
        "baseline changed while buffer stop unconfirmed");

  FakeWaveformIo config;
  config.change_config = true;
  result = capture(config);
  check(result.report.error && result.report.error->code == "capture_context_changed" && !result.batch &&
        config.files.at(config.mapping.feature_path / "sensor_acquisition_mode") == "feature" &&
        !result.report.cleanup_required, "external mode change accepted or overwritten during cleanup");
  FakeWaveformIo version;
  version.change_version = true;
  result = capture(version);
  check(result.report.error && result.report.error->code == "capture_context_changed" && !result.batch,
        "configuration version change accepted because mode text stayed the same");

  FakeWaveformIo active_raw;
  active_raw.files[active_raw.mapping.raw_path / "raw_active"] = "1";
  active_raw.files[active_raw.mapping.feature_path / "sensor_acquisition_status"] =
      FakeWaveformIo::schedule("feature", "raw", true);
  active_raw.apply_pending_config = true;
  result = capture(active_raw);
  check(result.batch && active_raw.trigger_count == 1, "driver-owned manual raw window blocked sound submission");

  for (unsigned scenario = 0; scenario < 6; ++scenario) {
    FakeWaveformIo blocked;
    if (scenario == 0) blocked.files[blocked.mapping.feature_path / "sensor_alternating_sound_en"] = "1";
    if (scenario == 1) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] =
        FakeWaveformIo::schedule("sound", "sound");
    if (scenario == 2) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] =
        FakeWaveformIo::schedule("off", "sound", true);
    if (scenario == 3) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] =
        FakeWaveformIo::schedule("alternating", "raw", true);
    if (scenario == 4) blocked.files.erase(blocked.mapping.feature_path / "sensor_acquisition_status");
    if (scenario == 5) blocked.files[blocked.mapping.feature_path / "sensor_acquisition_status"] = "route=raw";
    result = capture(blocked);
    check(result.report.error && !result.batch && blocked.writes.empty() && !result.report.cleanup_required &&
          blocked.trigger_count == 0, "unsafe/unknown scheduler state still mutated device");
    if (scenario < 3) check(result.report.error->code == "automatic_sound_active", "automatic sound conflict misclassified");
  }
  auto valid_state = FakeWaveformIo::schedule();
  check(parse_acquisition_state(valid_state).data.has_value(), "valid scheduler state rejected");
  check(parse_acquisition_state(FakeWaveformIo::schedule("raw", "raw", false,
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
      with_value("config_pending=0 feature_valid=1", "config_pending=1 feature_valid=1"),
      FakeWaveformIo::schedule("raw", "raw", false, "18446744073709551616")})
    check(!parse_acquisition_state(invalid), "invalid scheduler enum/number/consistency accepted");
  for (const auto &invalid : {valid_state + " busy=1", valid_state + " invalid-token",
      std::string("connection=ready"), valid_state + " config_version=-1"})
    check(!parse_acquisition_state(invalid), "malformed scheduler state accepted");
}

void cleanup_tests() {
  for (unsigned scenario = 0; scenario < 7; ++scenario) {
    FakeWaveformIo io;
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
  FakeWaveformIo stopping_io;
  std::atomic<bool> stopping{false};
  stopping_io.stop_on_trigger = &stopping;
  stopping_io.delay_ms = 20;
  const auto result = capture_waveform(stopping_io, stopping_io.mapping, capture_task(DeviceRole::sound, "1"), stopping);
  check(result.report.error && result.report.error->code == "service_stopping" && stopping_io.trigger_count == 1 &&
        !stopping_io.premature_cleanup && !stopping_io.owned && !stopping_io.opened && !result.report.cleanup_required,
        "stop during trigger skipped drain/join/baseline cleanup");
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
  const auto native = make_native_iio_io(DeviceRole::sound);
  const auto unowned = native->read_text(mapping.feature_path / "name");
  check(!unowned && unowned.error->code == "device_not_owned", "unowned capture read fell through to sysfs");
  check(::mkfifo((mapping.feature_path / "sensor_sound_capture").c_str(), 0200) == 0,
        "trigger trap fixture creation failed");
  const std::atomic<bool> stopped{false};
  const auto result = capture_waveform(mapping, capture_task(DeviceRole::sound, "1"), stopped, {});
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
    capture_in_off_mode();
    vibration_capture_tests();
    cleanup_tests();
    native_guard_test();
    std::cout << checks << " scan/waveform checks passed (synthetic IO only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
