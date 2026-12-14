#include "sensor/sensor.hpp"
#include "sensor/feature/feature.hpp"
#include "sensor/waveform/waveform.hpp"
#include "sensor/iio/iio.hpp"
#include "sensor/iio/iio_session.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <sys/stat.h>
#include <unistd.h>
using namespace edgesense;
namespace fs = std::filesystem;
namespace {
unsigned checks = 0;
void check(bool passed, const char *message) { if (!passed) throw std::runtime_error(message); ++checks; }
struct TemporaryDirectory {
  fs::path root;
  TemporaryDirectory() { char name[] = "/tmp/edgesense-common-XXXXXX"; const auto path = ::mkdtemp(name); if (!path) throw std::runtime_error("mkdtemp"); root = path; }
  ~TemporaryDirectory() { std::error_code error; fs::remove_all(root, error); }
};
// value 填模拟属性文本，如 "first"、"0" 或完整调度状态；函数自动补换行，只写测试临时目录。
void write(const fs::path &path, const std::string &value) { fs::create_directories(path.parent_path()); std::ofstream(path) << value << '\n'; }
// mode 如 "feature"/"sound"，route 如 "feature"/"none"；返回所有字段齐全的模拟状态行，版本由 version 转十进制。
std::string state(const std::string &mode = "feature", const std::string &route = "feature", unsigned version = 8) {
  return "connection=ready route=" + route + " busy=1 manual_active=1 manual_pending=0 idle_reason=none requested_mode=" + mode +
      " applied_mode=" + mode + " config_version=" + std::to_string(version) + " applied_config_version=" + std::to_string(version) + " config_pending=0 feature_valid=1";
}
void off_mode_status() {
  const auto pending = parse_acquisition_state(
      "connection=ready route=feature busy=1 manual_active=0 manual_pending=0 idle_reason=none "
      "requested_mode=off applied_mode=feature config_version=9 applied_config_version=8 config_pending=1 feature_valid=1");
  check(pending && pending.data->requested_mode == "off" && pending.data->applied_mode == "feature" &&
        pending.data->config_pending(), "pending switch to off was rejected or flattened");

  const auto startup = parse_acquisition_state(
      "connection=startup route=none busy=0 manual_active=0 manual_pending=0 idle_reason=startup "
      "requested_mode=off applied_mode=none config_version=1 applied_config_version=0 config_pending=1 feature_valid=1");
  check(startup && startup.data->applied_mode == "none" && startup.data->config_pending(),
        "unapplied mode was confused with off");

  const auto idle = parse_acquisition_state(
      "connection=ready route=none busy=0 manual_active=0 manual_pending=0 idle_reason=off "
      "requested_mode=off applied_mode=off config_version=9 applied_config_version=9 config_pending=0 feature_valid=0");
  check(idle && idle.data->applied_mode == "off" && idle.data->route == "none" && !idle.data->feature_valid &&
        idle.data->idle_reason == "off" && !idle.data->config_pending(), "idle off state was rejected");

  const auto capturing = parse_acquisition_state(
      "connection=ready route=sound busy=1 manual_active=1 manual_pending=1 idle_reason=none "
      "requested_mode=off applied_mode=off config_version=9 applied_config_version=9 config_pending=0 feature_valid=1");
  check(capturing && capturing.data->applied_mode == "off" && capturing.data->route == "sound" &&
        capturing.data->manual_active, "off mode masked the active manual route");

  check(!parse_acquisition_state(
      "connection=ready route=off busy=0 manual_active=0 manual_pending=0 idle_reason=off "
      "requested_mode=off applied_mode=off config_version=9 applied_config_version=9 config_pending=0 feature_valid=1"),
      "off was accepted as a route");
}

void snapshots_and_cache() {
  static_assert(std::is_abstract_v<IioSysfs> && std::is_abstract_v<IioDeviceIo> &&
                std::is_base_of_v<IioSysfs, IioDeviceIo>,
      "IioDeviceIo must extend pure-virtual IioSysfs without concrete native sysfs fallback");
  TemporaryDirectory temporary; DeviceMapping mapping;
  mapping.parent = temporary.root.string(); mapping.model = "custom-profile"; mapping.feature_path = temporary.root / "control";
  write(mapping.feature_path / "name", "ssf_mems_custom-profile");
  write(mapping.feature_path / "value", "first"); write(mapping.feature_path / "sensor_acquisition_status", state());
  std::vector<AttributeSpec> specs{{DeviceRole::feature, "value", AttributeAccess::read_only, true, AttributeReadPolicy::session},
      {DeviceRole::feature, "sensor_acquisition_status", AttributeAccess::read_only, true, AttributeReadPolicy::periodic},
      {DeviceRole::feature, "missing", AttributeAccess::read_only},
      {DeviceRole::feature, "loop", AttributeAccess::read_only},
      {DeviceRole::feature, "command", AttributeAccess::write_only, false, AttributeReadPolicy::never}};
  AttributeProfile profile;
  for (const auto &spec : specs) profile.emplace(attribute_key(spec.device_role, spec.attribute_path), spec);
  AttributeObservations properties; AttributeCache cache;
  AttributeReader reader(mapping, "1", profile, properties, &cache);
  specs.clear(); // Profile 拥有规范，多个读取器仅借用稳定的不可变表。
  static_assert(!std::is_constructible_v<AttributeReader, const DeviceMapping &, const std::string &,
      AttributeProfile &&, AttributeObservations &, AttributeCache *>,
      "temporary profile must not outlive its specification storage");
  check(reader.supports(DeviceRole::feature, "missing") && !properties.count("feature/missing"), "unobserved attribute reported absent");
  check(!reader.supports(DeviceRole::feature, "unsupported") && !reader.read(DeviceRole::feature, "unsupported") &&
      !properties.count("feature/unsupported"), "unsupported attribute created a device observation");
  check(!reader.read(DeviceRole::feature, "missing") && properties.at("feature/missing").present == std::optional<bool>(false) &&
      !properties.at("feature/missing").read_at.empty(), "missing node lost read-attempt evidence");
  fs::create_symlink("loop", mapping.feature_path / "loop");
  check(!reader.read(DeviceRole::feature, "loop") && !properties.at("feature/loop").present &&
      properties.at("feature/loop").error->system_errno == ELOOP, "I/O failure confused with confirmed absence");
  check(::mkfifo((mapping.feature_path / "command").c_str(), 0600) == 0, "command FIFO fixture");
  check(*reader.read(DeviceRole::feature, "value").data == "first", "reader bound to concrete model");
  write(mapping.feature_path / "value", "second");
  check(*reader.read(DeviceRole::feature, "value").data == "first", "dedup lost");
  check(*reader.read(DeviceRole::feature, "value", true).data == "second", "fresh read reused cache");
  reader.read_remaining(AttributeScope::telemetry);
  const auto &command = properties.at("feature/command");
  check(command.present == std::optional<bool>(true) && !command.text && command.read_at.empty() && !command.error,
      "command probe became a read attempt");
  const auto before = reader.acquisition_snapshot();
  write(mapping.feature_path / "sensor_acquisition_status", state("sound", "none", 9));
  const auto after = reader.acquisition_snapshot();
  check(before && after && before.data->state.config_version == 8 && after.data->state.config_version == 9, "state snapshot was cached");
  check(after.data->state.route == "none" && after.data->state.busy && after.data->state.manual_active, "driver fields discarded");
  fs::rename(mapping.feature_path, temporary.root / "removed"); write(mapping.feature_path / "sensor_acquisition_status", state());
  check(!reader.verified_device_identity(), "replaced endpoint still returned a verified identity");
  check(reader.acquisition_snapshot().error->code == "device_changed", "replacement with matching versions accepted");
}
class EndpointIo : public IioDeviceIo {
public:
  // enabled 模拟 buffer/enable，仅使用 "0"/"1"，例如初始 "0"；不表示已经访问真实 Buffer。
  fs::path endpoint; std::string enabled = "0"; bool owned = false, opened = false, fail_stop = false; unsigned commands = 0;
  explicit EndpointIo(fs::path path) : endpoint(std::move(path)) { settings[endpoint / "scan_elements/in_count1_en"] = "1"; }
  // 成功 data 为模拟 enabled，如 "0"；其他路径返回 unexpected_read，不自动创建节点。
  Result<std::string> read_text(const fs::path &path) override {
    if (path == endpoint / "buffer/enable") return {enabled, std::nullopt};
    const auto found = settings.find(path);
    if (found != settings.end()) return {found->second, std::nullopt};
    if (path == endpoint / "scan_elements/in_count0_index") return {std::string("0"), std::nullopt};
    if (path == endpoint / "scan_elements/in_count0_type") return {std::string("le:u16/16>>0"), std::nullopt};
    return failure<std::string>("unexpected_read", path.string());
  }
  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    if (path == endpoint / "buffer/enable") {
      if (value == "0" && fail_stop) return Error{"stop_failed", "injected"};
      enabled = value;
    } else if (path == endpoint / "buffer/length" || path == endpoint / "buffer/watermark" ||
        path == endpoint / "scan_elements/in_count0_en" || path == endpoint / "scan_elements/in_count1_en") {
      settings[path] = value;
    } else {
      ++commands;
      return Error{"unexpected_write", path.string()};
    }
    return std::nullopt;
  }
  Result<std::vector<std::string>> scan_channels(const fs::path &) override {
    return {std::vector<std::string>{"in_count0", "in_count1"}, std::nullopt};
  }
  std::map<fs::path, std::string> settings;
  std::vector<std::uint8_t> next_bytes;
  Result<bool> probe(const fs::path &path) override {
    const bool present = path == endpoint / "buffer/enable" || settings.count(path) != 0 ||
        path == endpoint / "scan_elements/in_count0_index" || path == endpoint / "scan_elements/in_count0_type";
    return {present, std::nullopt};
  }
  Result<std::string> sysfs_identity(const DeviceMapping &) override { return {std::string("identity"), std::nullopt}; }
  Result<std::string> stream_identity(const DeviceMapping &) override { return {std::string("identity"), std::nullopt}; }
  std::optional<Error> acquire(const DeviceMapping &, const std::string &) override { owned = true; return std::nullopt; }
  void release() noexcept override { owned = false; }
  std::optional<Error> open_stream(const fs::path &path) override { if (path != endpoint) return Error{"wrong_endpoint", "endpoint"}; opened = true; return std::nullopt; }
  Result<std::vector<std::uint8_t>> read_stream(std::size_t) override {
    std::vector<std::uint8_t> bytes;
    bytes.swap(next_bytes);
    return {std::move(bytes), std::nullopt};
  }
  std::optional<Error> wait_stream(std::chrono::milliseconds) override { return std::nullopt; }
  void close_stream() noexcept override { opened = false; }
};
void shared_sessions() {
  DeviceMapping mapping{"/physical/device", "xyzs", "/physical/device/feature", "/physical/device/raw", "/physical/device/sound", {}};
  for (const auto role : {DeviceRole::feature, DeviceRole::raw, DeviceRole::sound}) {
    EndpointIo io(role_path(mapping, role)); OperationReport report;
    AcquisitionSnapshot snapshot{*parse_acquisition_state(state()).data, "read-time"};
    run_operation(report, role, OperationKind::batch_capture, [&](OperationContext &operation) -> std::optional<Error> {
      IioSession session(io, mapping, role, operation);
      check(session.start_stream()->code == "invalid_session_state", "session streamed before acquiring");
      if (auto error = session.acquire()) return error;
      operation.before(snapshot);
      if (auto error = session.configure({"in_count0"}, 4, 1)) return error;
      check(io.settings.at(io.endpoint / "scan_elements/in_count1_en") == "0" &&
            session.layout().fields.size() == 1 && session.layout().record_size_bytes == 2,
            "unselected channel remained enabled or was included in the layout");
      if (auto error = session.start_stream()) return error;
      snapshot.state.config_version = 9; operation.after(snapshot); return std::nullopt;
    });
    check(report.succeeded() && report.route == role && !io.owned && !io.opened && io.enabled == "0", "session not reusable across roles");
    check(report.before_state->state.config_version == 8 && report.after_state->state.config_version == 9, "snapshots shared mutable data");
    check(io.commands == 0, "resource test issued an acquisition command");
  }
  OperationReport failed, independent; EndpointIo io(mapping.raw_path); io.fail_stop = true;
  run_operation(failed, DeviceRole::raw, OperationKind::batch_capture, [&](OperationContext &operation) -> std::optional<Error> {
    IioSession session(io, mapping, DeviceRole::raw, operation);
    if (auto error = session.acquire()) return error;
    if (auto error = session.configure({"in_count0"}, 4, 1)) return error;
    if (auto error = session.start_stream()) return error;
    return Error{"primary_failure", "first"};
  });
  run_operation(independent, DeviceRole::feature, OperationKind::observation, [](OperationContext &) -> std::optional<Error> { return std::nullopt; });
  check(failed.error->code == "primary_failure" && failed.cleanup_required && failed.cleanup_errors.size() == 1 && independent.succeeded(), "operation error/cleanup state leaked or primary error overwritten");

  const auto unowned_probe = make_native_iio_io(DeviceRole::feature)->probe(mapping.feature_path / "sensor_feature_capture");
  check(!unowned_probe && unowned_probe.error && unowned_probe.error->code == "device_not_owned",
        "NativeIioIo::probe bypassed device ownership check");

  for (const bool change_layout : {false, true}) {
    EndpointIo source(mapping.raw_path);
    OperationReport report;
    const std::atomic<bool> stopping{false};
    bool received = false;
    run_operation(report, DeviceRole::raw, OperationKind::batch_capture, [&](OperationContext &operation) -> std::optional<Error> {
      IioSession session(source, mapping, DeviceRole::raw, operation);
      if (auto error = session.acquire()) return error;
      if (auto error = session.configure({"in_count0"}, 4, 1)) return error;
      if (auto error = session.start_stream()) return error;
      source.next_bytes = {7, 0};
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
      return session.capture_with_blocking_trigger(1, stopping, deadline, [] { return std::nullopt; },
          [&](const ScanRecord &record) -> std::optional<Error> {
            const auto *value = scan_value<std::uint64_t>(record, "in_count0");
            received = value && *value == 7;
            if (change_layout) source.settings[source.endpoint / "scan_elements/in_count1_en"] = "1";
            return std::nullopt;
          });
    });
    check(received && !source.opened && source.enabled == "0", "subset record missing or stream leaked");
    check(change_layout ? report.error && report.error->code == "capture_context_changed" : report.succeeded(),
          "capture did not enforce its final layout");
  }
}
void route_isolation() {
  TemporaryDirectory temporary; const auto parent = temporary.root / "physical/serial0-0";
  const auto feature = parent / "iio:device1", sound = parent / "iio:device2";
  write(feature / "name", "ssf_mems_xyzs"); write(sound / "name", "ssf_mems_xyzs_sound"); fs::create_directory(temporary.root / "iio");
  fs::create_directory_symlink(feature, temporary.root / "iio/iio:device1"); fs::create_directory_symlink(sound, temporary.root / "iio/iio:device2");
  write(feature / "sensor_online", "1"); write(feature / "sensor_sample_age_ms", "50000"); write(feature / "sensor_acquisition_status", state());
  write(feature / "in_temp_raw", "2500"); write(feature / "in_temp_scale", "10"); write(sound / "buffer/enable", "0");
  write(sound / "sound_capture_status", "active_id=0 id=0 source=0 expected_samples=0 published_samples=0 sampling_rate_millihz=0 packets=0 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=0 error=0");
  SensorConfig config{"sensor", "sensor", "port", "xyzs", "serial0-0"};
  auto result = observe_sensor(temporary.root / "iio", config, 15000);
  check(!result.feature.report.succeeded() && result.sound.status && !waveform_capture_precondition(result, DeviceRole::sound), "bad feature data blocked sound");
  write(feature / "sensor_sample_age_ms", "0"); write(sound / "sound_capture_status", "invalid"); result = observe_sensor(temporary.root / "iio", config, 15000);
  check(result.feature.report.succeeded() && result.feature.measurements.at("temp").quantity && !result.sound.status, "bad sound status blocked feature");
  result.acquisition->state.feature_valid = false;
  check(!result.has_fresh_features(15000), "invalidated driver cache was still published as fresh");
  result.acquisition->state.feature_valid = true;
  ++result.acquisition->state.config_version;
  check(!result.has_fresh_features(15000), "old feature data survived a configuration epoch change");
  write(feature / "sensor_acquisition_status", state("sound", "none"));
  const auto automatic_sound = observe_sensor(temporary.root / "iio", config, 15000);
  check(automatic_sound.online && !automatic_sound.error && automatic_sound.acquisition->state.requested_mode == "sound" && automatic_sound.acquisition->state.route == "none", "observation imposed frontend mode limits");
}
} // namespace
int main() {
  try {
    off_mode_status();
    snapshots_and_cache();
    shared_sessions();
    route_isolation();
    std::cout << checks << " common acquisition checks passed (host only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
