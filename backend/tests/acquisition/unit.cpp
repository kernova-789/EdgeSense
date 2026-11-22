#include "sensor/sensor.hpp"
#include "sensor/iio/acquisition_state.hpp"
#include "sensor/iio/session.hpp"
#include "sensor/feature/observe.hpp"
#include "sensor/sound/state.hpp"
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
      " applied_mode=" + mode + " config_version=" + std::to_string(version) + " applied_config_version=" + std::to_string(version) + " config_pending=0";
}
void snapshots_and_cache() {
  TemporaryDirectory temporary; DeviceMapping mapping;
  mapping.parent = temporary.root.string(); mapping.model = "custom-profile"; mapping.feature_path = temporary.root / "control";
  write(mapping.feature_path / "value", "first"); write(mapping.feature_path / "sensor_acquisition_status", state());
  std::vector<AttributeSpec> specs{{"feature", "value", AttributeAccess::read_only, true, AttributeReadPolicy::session},
      {"feature", "sensor_acquisition_status", AttributeAccess::read_only, true, AttributeReadPolicy::periodic},
      {"feature", "missing", AttributeAccess::read_only},
      {"feature", "loop", AttributeAccess::read_only},
      {"feature", "command", AttributeAccess::write_only, false, AttributeReadPolicy::never}};
  AttributeProfile profile;
  for (const auto &spec : specs) profile.emplace(spec.device_role + "/" + spec.attribute_path, spec);
  AttributeObservations properties; AttributeCache cache;
  AttributeReader reader(mapping, "1", profile, properties, &cache, std::chrono::steady_clock::now());
  specs.clear(); // Profile 拥有规范，多个读取器仅借用稳定的不可变表。
  static_assert(!std::is_constructible_v<AttributeReader, const DeviceMapping &, const std::string &,
      AttributeProfile &&, AttributeObservations &, AttributeCache *, std::chrono::steady_clock::time_point>,
      "temporary profile must not outlive its specification storage");
  check(reader.supports("feature", "missing") && !properties.count("feature/missing"), "unobserved attribute reported absent");
  check(!reader.supports("feature", "unsupported") && !reader.read("feature", "unsupported") &&
      !properties.count("feature/unsupported"), "unsupported attribute created a device observation");
  check(!reader.read("feature", "missing") && properties.at("feature/missing").present == std::optional<bool>(false) &&
      !properties.at("feature/missing").read_at.empty(), "missing node lost read-attempt evidence");
  fs::create_symlink("loop", mapping.feature_path / "loop");
  check(!reader.read("feature", "loop") && !properties.at("feature/loop").present &&
      properties.at("feature/loop").error->system_errno == ELOOP, "I/O failure confused with confirmed absence");
  check(::mkfifo((mapping.feature_path / "command").c_str(), 0600) == 0, "command FIFO fixture");
  check(*reader.read("feature", "value").data == "first", "reader bound to concrete model");
  write(mapping.feature_path / "value", "second");
  check(*reader.read("feature", "value").data == "first", "dedup lost");
  check(*reader.read("feature", "value", true).data == "second", "fresh read reused cache");
  reader.read_remaining();
  const auto &command = properties.at("feature/command");
  check(command.present == std::optional<bool>(true) && !command.text && command.read_at.empty() && !command.error,
      "command probe became a read attempt");
  const auto before = read_acquisition_snapshot(reader);
  write(mapping.feature_path / "sensor_acquisition_status", state("sound", "none", 9));
  const auto after = read_acquisition_snapshot(reader);
  check(before && after && before.data->state.config_version == 8 && after.data->state.config_version == 9, "state snapshot was cached");
  check(after.data->state.route == "none" && after.data->state.busy && after.data->state.manual_active, "driver fields discarded");
  fs::rename(mapping.feature_path, temporary.root / "removed"); write(mapping.feature_path / "sensor_acquisition_status", state());
  check(!reader.verified_device_identity(), "replaced endpoint still returned a verified identity");
  check(read_acquisition_snapshot(reader).error->code == "device_changed", "replacement with matching versions accepted");
}
class EndpointIo : public IioDeviceIo {
public:
  // enabled 模拟 buffer/enable，仅使用 "0"/"1"，例如初始 "0"；不表示已经访问真实 Buffer。
  fs::path endpoint; std::string enabled = "0"; bool owned = false, opened = false, fail_stop = false; unsigned commands = 0;
  explicit EndpointIo(fs::path path) : endpoint(std::move(path)) {}
  // 成功 data 为模拟 enabled，如 "0"；其他路径返回 unexpected_read，不自动创建节点。
  Result<std::string> read_text(const fs::path &path) override { if (path == endpoint / "buffer/enable") return {enabled, std::nullopt}; return failure<std::string>("unexpected_read", path.string()); }
  // value 模拟 Buffer 开关，只由测试传 "0"/"1"，如 "1"；其他路径会计为意外命令。
  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    if (path != endpoint / "buffer/enable") { ++commands; return Error{"unexpected_write", path.string()}; }
    if (value == "0" && fail_stop) return Error{"stop_failed", "injected"};
    enabled = value;
    return std::nullopt;
  }
  // 返回空字段名列表，因为本测试只检验资源守卫，不配置或解码任何采集布局。
  Result<std::vector<std::string>> scan_channels(const fs::path &) override { return {std::vector<std::string>{}, std::nullopt}; }
  // 固定返回测试令牌 "identity"；不是生产指纹，不用于真实采集请求。
  Result<std::string> identity(const DeviceMapping &) override { return {std::string("identity"), std::nullopt}; }
  std::optional<Error> acquire(const DeviceMapping &) override { owned = true; return std::nullopt; }
  void release() noexcept override { owned = false; }
  std::optional<Error> open_stream(const fs::path &path) override { if (path != endpoint) return Error{"wrong_endpoint", "endpoint"}; opened = true; return std::nullopt; }
  Result<std::vector<std::uint8_t>> read_stream(std::size_t) override { return {std::vector<std::uint8_t>{}, std::nullopt}; }
  std::optional<Error> wait_stream(std::chrono::milliseconds) override { return std::nullopt; }
  void close_stream() noexcept override { opened = false; }
};
void shared_sessions() {
  DeviceMapping mapping{"/physical/device", "xyzs", "/physical/device/feature", "/physical/device/raw", "/physical/device/sound", {}};
  for (const auto role : {DeviceRole::feature, DeviceRole::raw, DeviceRole::sound}) {
    EndpointIo io(role_path(mapping, role)); OperationReport report;
    AcquisitionSnapshot snapshot{*parse_acquisition_state(state()).data, "read-time"};
    run_operation(report, role, OperationKind::batch_capture, [&](OperationContext &operation) -> std::optional<Error> {
      IioSession session(io, io, io, mapping, role, operation);
      if (auto error = session.acquire()) return error;
      operation.before(snapshot); session.claim_buffer();
      if (auto error = session.open_stream()) return error;
      if (auto error = session.enable_buffer()) return error;
      snapshot.state.config_version = 9; operation.after(snapshot); return std::nullopt;
    });
    check(report.succeeded() && report.route == role && !io.owned && !io.opened && io.enabled == "0", "session not reusable across roles");
    check(report.before_state->state.config_version == 8 && report.after_state->state.config_version == 9, "snapshots shared mutable data");
    check(io.commands == 0, "resource test issued an acquisition command");
  }
  OperationReport failed, independent; EndpointIo io(mapping.raw_path); io.fail_stop = true;
  run_operation(failed, DeviceRole::raw, OperationKind::batch_capture, [&](OperationContext &operation) -> std::optional<Error> {
    IioSession session(io, io, io, mapping, DeviceRole::raw, operation);
    if (auto error = session.acquire()) return error;
    session.claim_buffer(); if (auto error = session.open_stream()) return error; if (auto error = session.enable_buffer()) return error;
    return Error{"primary_failure", "first"};
  });
  run_operation(independent, DeviceRole::feature, OperationKind::observation, [](OperationContext &) -> std::optional<Error> { return std::nullopt; });
  check(failed.error->code == "primary_failure" && failed.cleanup_required && failed.cleanup_errors.size() == 1 && independent.succeeded(), "operation error/cleanup state leaked or primary error overwritten");
}
void route_isolation() {
  TemporaryDirectory temporary; const auto parent = temporary.root / "physical/serial0-0";
  const auto feature = parent / "iio:device1", sound = parent / "iio:device2";
  write(feature / "name", "ssf_mems_xyzs"); write(sound / "name", "ssf_mems_xyzs_sound"); fs::create_directory(temporary.root / "iio");
  fs::create_directory_symlink(feature, temporary.root / "iio/iio:device1"); fs::create_directory_symlink(sound, temporary.root / "iio/iio:device2");
  write(feature / "sensor_online", "1"); write(feature / "sensor_sample_age_ms", "50000"); write(feature / "sensor_acquisition_status", state());
  write(feature / "in_temp_raw", "2500"); write(feature / "in_temp_scale", "10"); write(sound / "buffer/enable", "0");
  write(sound / "sound_capture_status", "active=0 packets=0 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=0 error=0");
  SensorConfig config{"sensor", "sensor", "port", "xyzs", "serial0-0"};
  auto result = observe_sensor(temporary.root / "iio", config, 15000);
  check(!result.feature.report.succeeded() && result.sound.status && !sound_capture_precondition(result.online, result.sound, result.properties, result.acquisition), "bad feature data blocked sound");
  write(feature / "sensor_sample_age_ms", "0"); write(sound / "sound_capture_status", "invalid"); result = observe_sensor(temporary.root / "iio", config, 15000);
  check(result.feature.report.succeeded() && result.feature.measurements.at("temp").quantity && !result.sound.status, "bad sound status blocked feature");
  ++result.acquisition->state.config_version;
  check(!result.has_fresh_features(15000), "old feature data survived a configuration epoch change");
  write(feature / "sensor_acquisition_status", state("sound", "none"));
  const auto sound_only = observe_sensor(temporary.root / "iio", config, 15000, nullptr, std::chrono::steady_clock::now(), DeviceRole::sound);
  check(sound_only.online && !sound_only.error && sound_only.acquisition->state.requested_mode == "sound" && sound_only.acquisition->state.route == "none" &&
      sound_only.feature.report.started_at.empty() && !sound_only.properties.count("feature/in_temp_raw"), "sound refresh executed feature work or imposed frontend mode limits");
}
} // namespace
int main() { try { snapshots_and_cache(); shared_sessions(); route_isolation(); std::cout << checks << " common acquisition checks passed (host sound_only)\n"; return 0; }
  catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; } }
