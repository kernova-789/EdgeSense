#include "sensor/iio_scan.hpp"
#include "sensor/sound_capture.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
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

class FakeSoundIo : public SoundDeviceIo {
public:
  DeviceMapping mapping{"/physical/serial0-0", "xyzs", "/physical/serial0-0/iio:device1",
                         "/physical/serial0-0/iio:device2", "/physical/serial0-0/iio:device3", {}};
  std::map<fs::path, std::string> files;
  std::vector<std::pair<fs::path, std::string>> writes;
  std::mutex mutex;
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
  bool restore_failure = false;
  bool disable_unconfirmed = false;
  bool mode_unconfirmed = false;
  bool change_clock = false;
  bool opened = false;
  unsigned delay_ms = 0;
  std::uint32_t captures = 7;

  FakeSoundIo() {
    for (const auto *role : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path})
      files[*role / "buffer/enable"] = "0";
    files[mapping.feature_path / "sensor_online"] = "1";
    files[mapping.raw_path / "raw_active"] = "0";
    files[mapping.feature_path / "sensor_acquisition_mode"] = "alternating";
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
  std::vector<std::string> names() const {
    return {"in_count0_sound", "in_count1_packet_sequence", "in_count2_sample_index", "in_timestamp"};
  }
  std::string status(unsigned packets) const {
    return "active=0 packets=" + std::to_string(packets) + " sequence_gaps=" + (bad_quality ? "1" : "0") +
      " crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=" + std::to_string(captures) + " error=0";
  }
  Result<std::string> read_text(const fs::path &path) override {
    std::lock_guard<std::mutex> lock(mutex);
    const auto found = files.find(path);
    if (found == files.end()) return {std::nullopt, Error{"ENOENT", "missing test attribute", ENOENT}};
    return {found->second, std::nullopt};
  }
  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    if (path == mapping.feature_path / "sensor_sound_capture") {
      std::this_thread::sleep_for(std::chrono::milliseconds{delay_ms});
      std::lock_guard<std::mutex> lock(mutex);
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
      if (trigger_eintr) return Error{"EINTR", "injected ambiguous trigger", EINTR};
      return std::nullopt;
    }
    std::lock_guard<std::mutex> lock(mutex);
    writes.emplace_back(path, value);
    if (disable_unconfirmed && trigger_count && path == mapping.sound_path / "buffer/enable" && value == "0")
      return std::nullopt;
    if (mode_unconfirmed && path == mapping.feature_path / "sensor_acquisition_mode" && value == "feature")
      return std::nullopt;
    if (restore_failure && trigger_count && path == mapping.sound_path / "buffer/length" && value == "64")
      return Error{"restore_failed", "injected restore failure"};
    files[path] = value;
    return std::nullopt;
  }
  Result<std::vector<std::string>> scan_channels(const fs::path &) override { return {names(), std::nullopt}; }
  Result<std::string> identity(const DeviceMapping &) override {
    std::lock_guard<std::mutex> lock(mutex);
    return {changed ? "new-generation" : "test-generation", std::nullopt};
  }
  std::optional<Error> acquire(const DeviceMapping &) override { return std::nullopt; }
  std::optional<Error> open_stream(const fs::path &) override { opened = true; return std::nullopt; }
  Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum) override {
    std::lock_guard<std::mutex> lock(mutex);
    const auto size = std::min({bytes.size() - position, chunk, maximum});
    std::vector<std::uint8_t> result(bytes.begin() + position, bytes.begin() + position + size);
    position += size;
    return {std::move(result), std::nullopt};
  }
  std::optional<Error> wait_stream(std::chrono::milliseconds) override {
    std::this_thread::sleep_for(std::chrono::microseconds{100});
    return std::nullopt; // Deliberately no readiness signal; timeout-drain must still consume.
  }
  void close_stream() noexcept override { opened = false; }
};

SoundCaptureOutcome capture(FakeSoundIo &io, std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
  const std::atomic<bool> stopped{false};
  return capture_sound(io.mapping, "revision", "generation", "operation", stopped, &io, timeout);
}

void capture_tests() {
  FakeSoundIo io;
  auto saved = io.files;
  auto result = capture(io);
  check(result.batch && !result.error && !result.recovery_required, "valid fake capture failed");
  check(result.batch->samples.size() == 4096 && result.batch->samples.front() == -2048 &&
        result.batch->samples.back() == 2047 && result.batch->device_generation == "generation",
        "sound samples/generation were not preserved");
  check(io.trigger_count == 1 && !io.opened, "trigger repeat or leaked stream");
  saved[io.mapping.sound_path / "sound_capture_status"] = io.files.at(io.mapping.sound_path / "sound_capture_status");
  check(saved == io.files, "successful capture did not restore exact configuration");
  check(result.evidence.received_samples == 4096 && result.evidence.received_bytes == 65536 &&
      result.evidence.trigger_succeeded && result.evidence.before_status->captures == 7 &&
      result.evidence.after_status->captures == 8, "capture evidence incomplete");

  FakeSoundIo wrapping;
  wrapping.captures = std::numeric_limits<std::uint32_t>::max();
  wrapping.files[wrapping.mapping.sound_path / "sound_capture_status"] = wrapping.status(0);
  check(capture(wrapping).batch != nullptr, "capture counter wrap rejected");

  for (unsigned scenario = 0; scenario < 8; ++scenario) {
    FakeSoundIo bad;
    if (scenario == 0) bad.sample_count = 4095;
    if (scenario == 1) bad.sample_count = 4097;
    if (scenario == 2) bad.partial = true;
    if (scenario == 3) bad.bad_sequence = true;
    if (scenario == 4) bad.bad_timestamp = true;
    if (scenario == 5) bad.bad_quality = true;
    if (scenario == 6) bad.trigger_eintr = true;
    if (scenario == 7) bad.restore_failure = true;
    const auto failed = capture(bad);
    check(failed.error && !failed.batch && bad.trigger_count == 1 && !bad.opened,
          "invalid/uncertain sound became a success or trigger repeated");
    if (scenario == 6) check(failed.error->code == "EINTR", "ambiguous trigger errno lost");
    if (scenario == 7) check(failed.recovery_required && !failed.evidence.restore_errors.empty(),
                              "restore failure not quarantined");
    else check(!failed.recovery_required, "normal validation failure unexpectedly prevented restore");
  }
  FakeSoundIo active;
  active.files[active.mapping.raw_path / "buffer/enable"] = "1";
  result = capture(active);
  check(result.error && result.error->code == "external_buffer_active" && active.writes.empty(),
        "external buffer was taken over");

  FakeSoundIo changed;
  changed.change_on_trigger = true;
  result = capture(changed);
  check(result.error && result.recovery_required && !result.batch,
        "replacement accepted or restore attempted to replacement");
  check(changed.files.at(changed.mapping.sound_path / "buffer/enable") == "1",
        "replacement was modified during restoration");

  FakeSoundIo slow;
  slow.delay_ms = 20;
  result = capture(slow, std::chrono::milliseconds{1});
  check(result.error && result.error->code == "sound_capture_timeout" && slow.trigger_count == 1 &&
        !slow.opened && !result.recovery_required, "timeout retriggered or skipped join/restore");

  FakeSoundIo stopped;
  const std::atomic<bool> stop{true};
  result = capture_sound(stopped.mapping, "r", "g", "o", stop, &stopped);
  check(result.error && result.error->code == "service_stopping" && stopped.writes.empty(),
        "stopped service triggered hardware");

  FakeSoundIo clock;
  clock.change_clock = true;
  result = capture(clock);
  check(result.error && result.error->code == "capture_context_changed" && !result.batch,
        "changed timestamp clock accepted");

  FakeSoundIo unknown_clock;
  unknown_clock.files.erase(unknown_clock.mapping.sound_path / "current_timestamp_clock");
  result = capture(unknown_clock);
  check(result.batch && result.batch->source_clock == "unknown", "missing clock falsely claimed UTC or rejected");

  FakeSoundIo unconfirmed;
  unconfirmed.disable_unconfirmed = true;
  result = capture(unconfirmed);
  check(result.error && result.recovery_required && !result.batch, "unconfirmed buffer stop accepted");
  check(unconfirmed.files.at(unconfirmed.mapping.sound_path / "buffer/length") == "8192",
        "layout/length restoration proceeded while buffer stop unconfirmed");

  FakeSoundIo mode;
  mode.mode_unconfirmed = true;
  result = capture(mode);
  check(result.error && mode.trigger_count == 0, "unconfirmed mode still triggered sound");

  FakeSoundIo active_raw;
  active_raw.files[active_raw.mapping.raw_path / "raw_active"] = "1";
  result = capture(active_raw, std::chrono::milliseconds{1});
  check(result.error && result.error->code == "device_not_ready" && active_raw.trigger_count == 0,
        "active raw route was ignored or trigger retried");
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
  check(result.error && result.error->code == "invalid_iio_device" && !result.evidence.trigger_attempted &&
        result.evidence.saved_settings.empty(), "production accepted ordinary sysfs fixture as real character device");
  std::string mode;
  std::ifstream(mapping.feature_path / "sensor_acquisition_mode") >> mode;
  check(mode == "alternating", "character-device preflight failure modified sysfs fixture");
}
} // namespace

int main() {
  try {
    scan_tests();
    capture_tests();
    native_guard_test();
    std::cout << checks << " scan/sound checks passed (synthetic IO only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
