#include "sensor/sound/state.hpp"
#include "sensor/models/attributes.hpp"
#include "api/serialization.hpp"
#include "sensor/iio/attributes.hpp"
#include "sensor/iio/acquisition_state.hpp"
#include "sensor/sensor.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace edgesense;

namespace {
int checks = 0;

void check(bool condition, const char *message) {
  if (!condition) throw std::runtime_error(message);
  ++checks;
}

// text 是模拟属性原文，如 "16000"，函数补换行；只写入夹具临时目录。
void write(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  std::ofstream stream(path);
  stream << text << '\n';
  if (!stream) throw std::runtime_error("fixture write failed");
}

struct TemporaryDirectory {
  fs::path path;
  TemporaryDirectory() {
    char pattern[] = "/tmp/edgesense-attribute-tests-XXXXXX";
    const auto directory = ::mkdtemp(pattern);
    if (!directory) throw std::runtime_error("mkdtemp failed");
    path = directory;
  }
  ~TemporaryDirectory() {
    std::error_code error;
    fs::remove_all(path, error);
  }
};

struct Descriptor {
  int fd;
  ~Descriptor() { if (fd >= 0) ::close(fd); }
};

// parent 如 "serial0-0"，name 如 "ssf_mems_xyzs_sound"；两者共同生成临时物理目录和 IIO 链接。
fs::path device(const fs::path &root, const std::string &parent, int number,
                const std::string &name) {
  const auto actual = root / "physical" / parent / ("iio:device" + std::to_string(number));
  write(actual / "name", name);
  fs::create_directories(root / "iio");
  fs::create_directory_symlink(actual, root / "iio" / actual.filename());
  return actual;
}

// model 如 "xyz"/"xyzs"；用于生成 name="ssf_mems_xyzs" 和一组模拟特征读回，不是配置设备 ID。
void feature_input(const fs::path &feature, const std::string &model = "xyzs") {
  write(feature / "name", "ssf_mems_" + model);
  write(feature / "sensor_online", "1");
  write(feature / "sensor_sample_age_ms", "0");
  write(feature / "sensor_acquisition_mode", "feature");
  write(feature / "sensor_acquisition_status",
      "connection=ready route=raw busy=1 manual_active=1 manual_pending=0 idle_reason=none "
      "requested_mode=feature applied_mode=feature config_version=1 applied_config_version=1 config_pending=0");
  write(feature / "in_temp_raw", "2500");
  write(feature / "in_temp_scale", "10");
}

// role/path 如 "feature" / "sensor_online"；内部查询键为 "feature/sensor_online"，不能重复 role 前缀。
const AttributeSpec *find_spec(const AttributeProfile &specs,
                               const std::string &role, const std::string &path) {
  const auto found = specs.find(role + "/" + path);
  return found == specs.end() ? nullptr : &found->second;
}

void verify_profiles() {
  for (const auto *model : {"xyz", "xyzs"}) {
    const auto &specs = attributes_for_model(model);
    for (const auto &entry : specs) {
      const auto &spec = entry.second;
      check(entry.first == spec.device_role + "/" + spec.attribute_path,
            "profile key disagrees with definition");
      check(!fs::path(spec.attribute_path).is_absolute() &&
                spec.attribute_path.find("..") == std::string::npos,
            "profile exposes an unsafe path");
      if (spec.access == AttributeAccess::write_only)
        check(spec.read_policy == AttributeReadPolicy::never, "write-only attribute scheduled for reading");
    }
    const auto *online = find_spec(specs, "feature", "sensor_online");
    check(online && online->required && online->read_policy == AttributeReadPolicy::periodic,
          "online status not required and periodic");
    const auto *available = find_spec(specs, "feature", "sensor_acquisition_mode_available");
    check(available && available->read_policy == AttributeReadPolicy::session,
          "fixed mode list repeatedly scheduled");
    const auto *baudrate = find_spec(specs, "feature", "sensor_baudrate");
    check(baudrate && baudrate->read_policy == AttributeReadPolicy::slow,
          "serial baudrate read not scheduled slowly");
    const auto *offset = find_spec(specs, "feature", "in_temp_offset");
    check(offset && !offset->required, "optional offset became mandatory");
  }
  const auto &xyz = attributes_for_model("xyz");
  const auto &xyzs = attributes_for_model("xyzs");
  check(find_spec(xyz, "feature", "in_distance_x_peak_to_peak_raw") != nullptr,
        "XYZ displacement missing");
  check(find_spec(xyzs, "feature", "in_distance_x_peak_to_peak_raw") == nullptr,
        "XYZ displacement leaked into XYZS");
  check(find_spec(xyz, "feature", "sensor_sound_capture") == nullptr,
        "XYZ falsely supports sound trigger");
  const auto *sound_trigger = find_spec(xyzs, "feature", "sensor_sound_capture");
  check(sound_trigger && sound_trigger->access == AttributeAccess::write_only &&
            sound_trigger->read_policy == AttributeReadPolicy::never,
        "XYZS sound trigger not explicitly write-only");
  check(find_spec(xyzs, "sound", "sound_capture_status") != nullptr,
        "XYZS sound status missing");
  for (const auto *model : {"xyz", "xyzs"}) {
    const auto *status = find_spec(attributes_for_model(model), "feature", "sensor_acquisition_status");
    check(status && status->read_policy == AttributeReadPolicy::periodic,
          "scheduler status not refreshed each observation");
  }
  check(find_spec(xyz, "feature", "sensor_alternating_sound_en") == nullptr &&
        find_spec(xyzs, "feature", "sensor_alternating_sound_en") != nullptr,
        "automatic sound selection mixed between model profiles");
  check(find_spec(xyzs, "feature", "in_count6_startup_flags_scale") == nullptr,
        "startup flags incorrectly requires scale");
}

void verify_sound_and_unsupported() {
  TemporaryDirectory fixture;
  const auto feature = device(fixture.path, "serial0-0", 7, "ssf_mems_xyzs");
  const auto sound = device(fixture.path, "serial0-0", 19, "ssf_mems_xyzs_sound");
  feature_input(feature);
  write(sound / "sampling_frequency", "16000");
  write(sound / "sound_batch_samples", "4096");
  // 完整的合法声音状态基线；如 packets=64、captures=7、error=0，下文会改变字段验证异常处理。
  const std::string valid_status =
      "active=0 packets=64 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=7 error=0";
  write(sound / "sound_capture_status", valid_status);
  write(sound / "buffer/enable", "0");
  write(feature / "buffer/enable", "1");
  check(::mkfifo((feature / "sensor_sound_capture").c_str(), 0600) == 0, "trigger FIFO failed");
  check(::mkfifo((feature / "sensor_firmware_update").c_str(), 0600) == 0, "firmware FIFO failed");
  check(::mkfifo((feature / "unregistered_attribute").c_str(), 0600) == 0, "unknown FIFO failed");
  Descriptor watch{::inotify_init1(IN_NONBLOCK | IN_CLOEXEC)};
  check(watch.fd >= 0, "cannot observe fixture access");
  for (const auto *name : {"sensor_sound_capture", "sensor_firmware_update", "unregistered_attribute"})
    check(::inotify_add_watch(watch.fd, (feature / name).c_str(), IN_OPEN | IN_ACCESS) >= 0,
          "cannot watch write-only or unregistered fixture");
  SensorConfig sensor{"sound", "sound fixture", "RS485-1", "xyzs", "serial0-0"};
  Config config;
  config.iio_root = fixture.path / "iio";
  config.sensors = {sensor};
  auto observation = observe_sensor(config.iio_root, sensor, 15000);
  std::array<char, 4096> access_events{};
  check(::read(watch.fd, access_events.data(), access_events.size()) == -1 && errno == EAGAIN,
        "write-only or unregistered attribute was opened");
  auto document = telemetry_json(config, 0, observation);
  check(observation.sound.status.has_value(), "valid sound status discarded");
  check(document.at("sound").at("status").at("captures") == 7, "parsed captures missing");
  check(document.at("mapping").at("soundDevice") == sound.string(), "sound mapping not exposed");
  check(!document.at("deviceCapabilities").at("soundCapture").at("available").get<bool>(),
        "read-only stage claims executable sound capture");
  config.enable_sound_capture = true;
  check(!sound_capture_precondition(observation.online, observation.sound, observation.properties, observation.acquisition) &&
        telemetry_json(config, 0, observation).at("deviceCapabilities").at("soundCapture").at("available").get<bool>(),
        "feature consumer blocked manual sound or capability disagreed with admission");
  auto automatic = observation;
  automatic.properties.at("feature/sensor_acquisition_status").text =
      "connection=ready route=none busy=0 manual_active=0 manual_pending=0 idle_reason=buffer_disabled "
      "requested_mode=sound applied_mode=sound config_version=2 applied_config_version=2 config_pending=0";
  automatic.acquisition->state.requested_mode = "sound";
  automatic.acquisition->state.applied_mode = "sound";
  check(sound_capture_precondition(automatic.online, automatic.sound, automatic.properties, automatic.acquisition)->code == "automatic_sound_active" &&
        telemetry_json(config, 0, automatic).at("deviceCapabilities").at("soundCapture").at("reason") == "automatic_sound_active",
        "idle automatic sound was not rejected consistently");
  automatic.properties.erase("feature/sensor_acquisition_status");
  automatic.acquisition.reset();
  check(sound_capture_precondition(automatic.online, automatic.sound, automatic.properties, automatic.acquisition)->code == "acquisition_status_unavailable",
        "legacy driver silently fell back to mode switching");
  for (const auto *path : {"feature/sensor_sound_capture", "feature/sensor_firmware_update"}) {
    const auto &command = observation.properties.at(path);
    check(command.present == std::optional<bool>(true) && !command.text && command.read_at.empty(),
          "write-only attribute was read instead of probed");
  }
  check(!observation.properties.count("feature/unregistered_attribute"), "unregistered attribute was read");
  check(!document.contains("attributeCapabilities"), "duplicate attribute output retained");
  const auto partial = observe_sensor(config.iio_root, sensor, 15000, nullptr,
      std::chrono::steady_clock::now(), DeviceRole::sound);
  const auto unread = telemetry_json(config, 0, partial).at("attributes").at("feature/in_temp_raw");
  check(unread.at("supported") == true && unread.at("present").is_null() &&
      unread.at("value").is_null() && unread.at("at").is_null() && unread.at("error").is_null(),
      "unobserved supported property confused with missing or unsupported");
  check(!observation.error && observation.feature.measurements.at("temp").quantity.has_value(),
        "optional metadata failure poisoned valid feature value");
  const auto &offset = document.at("attributes").at("feature/in_temp_offset");
  check(offset.at("supported") == true && offset.at("present") == false,
        "optional missing offset reported unsupported");
  check(*observation.feature.measurements.at("temp").offset == 0.0,
        "missing optional offset stopped zero fallback");

  for (const auto &invalid_status : {
           std::string("active=0 packets=64 error=0"),
           std::string("active=2 packets=64 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=7 error=0"),
           std::string("active=0 packets=-1 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=7 error=0"),
           std::string("active=0 packets=4294967296 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=7 error=0"),
           valid_status + " active=1",
           valid_status + " invalid-token"}) {
    write(sound / "sound_capture_status", invalid_status);
    observation = observe_sensor(config.iio_root, sensor, 15000);
    check(!observation.sound.status, "malformed sound status accepted");
    const auto &attribute = observation.properties.at("sound/sound_capture_status");
    check(attribute.text.has_value() && attribute.present == std::optional<bool>(true) &&
              attribute.error && attribute.error->code == "invalid_sound_status",
          "malformed status did not preserve text and explicit parse error");
    check(!observation.error && observation.feature.measurements.at("temp").quantity.has_value(),
          "malformed sound status stopped independent feature observation");
  }
  write(sound / "sound_capture_status",
        "error=-5 captures=7 buffer_drops=0 ignored_bytes=0 crc_errors=0 sequence_gaps=0 packets=64 active=0");
  observation = observe_sensor(config.iio_root, sensor, 15000);
  check(observation.sound.status && observation.sound.status->error == -5,
        "valid negative driver errno or reordered status rejected");

  write(sound / "sound_capture_status",
        "active=0 packets=0 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=0 error=0");
  observation = observe_sensor(config.iio_root, sensor, 15000);
  check(observation.sound.status && observation.sound.status->packets == 0 &&
            observation.sound.status->captures == 0,
        "valid pre-capture status confused with missing sound data");
  const auto scheduler_text = *observation.properties.at("feature/sensor_acquisition_status").text;
  write(feature / "sensor_acquisition_status", "connection=ready route=raw");
  observation = observe_sensor(config.iio_root, sensor, 15000);
  check(observation.error && !observation.feature.report.succeeded() &&
        observation.properties.at("feature/sensor_acquisition_status").error->code == "invalid_acquisition_status" &&
        sound_capture_precondition(observation.online, observation.sound, observation.properties, observation.acquisition)->code == "invalid_acquisition_status",
        "invalid scheduler state poisoned feature values or lost the admission error");
  fs::remove(feature / "sensor_acquisition_status");
  observation = observe_sensor(config.iio_root, sensor, 15000);
  check(observation.error && !observation.feature.report.succeeded() &&
        sound_capture_precondition(observation.online, observation.sound, observation.properties, observation.acquisition)->code == "acquisition_status_unavailable",
        "legacy read-only observation broke or manual sound silently fell back");
  write(feature / "sensor_acquisition_status", scheduler_text);
  fs::remove(sound / "sound_capture_status");
  observation = observe_sensor(config.iio_root, sensor, 15000);
  check(!observation.sound.status && !observation.error &&
            observation.feature.measurements.at("temp").quantity.has_value(),
        "missing optional sound status poisoned valid feature observation");
  check(observation.properties.at("sound/sound_capture_status").present ==
            std::optional<bool>(false),
        "missing supported sound status not reported as absent");

  fs::remove(fixture.path / "iio" / sound.filename());
  document = telemetry_json(config, 0, observe_sensor(config.iio_root, sensor, 15000));
  check(document.at("sound").at("status").is_null() && document.at("mapping").at("soundDevice").is_null(),
        "missing sound role retained old status");
  check(document.at("deviceCapabilities").at("soundCapture").at("supported") == true &&
            document.at("deviceCapabilities").at("soundCapture").at("reason") == "device_missing",
        "missing XYZS sound role reported unsupported");

  TemporaryDirectory xyz_fixture;
  const auto xyz_feature = device(xyz_fixture.path, "serial0-0", 6, "ssf_mems_xyz");
  feature_input(xyz_feature, "xyz");
  SensorConfig xyz_sensor{"xyz", "XYZ fixture", "RS485-1", "xyz", "serial0-0"};
  config.iio_root = xyz_fixture.path / "iio";
  config.sensors = {xyz_sensor};
  document = telemetry_json(config, 0, observe_sensor(config.iio_root, xyz_sensor, 15000));
  check(document.at("deviceCapabilities").at("soundCapture").at("supported") == false &&
            document.at("deviceCapabilities").at("soundCapture").at("reason") == "model_not_supported",
        "XYZ sound support guessed from an absent path");
  const auto &unsupported = document.at("attributes").at("feature/sensor_sound_capture");
  check(unsupported.at("supported") == false && unsupported.at("present").is_null(),
        "unsupported attribute confused with missing supported attribute");
}

void verify_cache() {
  TemporaryDirectory fixture;
  const auto feature = device(fixture.path, "serial0-0", 8, "ssf_mems_xyzs");
  feature_input(feature);
  write(feature / "sensor_acquisition_mode_available", "raw feature alternating");
  write(feature / "sensor_baudrate", "128000");
  SensorConfig sensor{"cache", "cache fixture", "RS485-1", "xyzs", "serial0-0"};
  AttributeCache cache;
  const auto started = std::chrono::steady_clock::time_point{std::chrono::seconds{100}};
  const auto observe = [&](int seconds) {
    return observe_sensor(fixture.path / "iio", sensor, 15000, &cache,
                          started + std::chrono::seconds{seconds});
  };
  auto first = observe(0);
  const auto first_static_time = first.properties.at("feature/sensor_acquisition_mode_available").read_at;
  write(feature / "sensor_acquisition_mode_available", "feature");
  write(feature / "sensor_baudrate", "256000");
  write(feature / "in_temp_raw", "2700");
  auto next = observe(1);
  check(*next.properties.at("feature/sensor_acquisition_mode_available").text == "raw feature alternating",
        "session attribute reread each observation");
  check(next.properties.at("feature/sensor_acquisition_mode_available").read_at == first_static_time,
        "cached read timestamp was renewed");
  check(*next.properties.at("feature/sensor_baudrate").text == "128000",
        "slow serial attribute reread before deadline");
  check(next.feature.measurements.at("temp").quantity &&
            std::abs(next.feature.measurements.at("temp").quantity->output_value - 27) < 1e-9,
        "periodic measurement stopped refreshing");

  // 静态读取失败不能被永久缓存：同一设备恢复提供属性后下一轮可读到。
  check(!next.properties.at("feature/sensor_poll_mode_available").text, "fixture unexpectedly has poll modes");
  write(feature / "sensor_poll_mode_available", "fixed adaptive");
  next = observe(2);
  check(next.properties.at("feature/sensor_poll_mode_available").text == std::optional<std::string>("fixed adaptive"),
        "failed session read permanently cached");
  next = observe(31);
  check(next.properties.at("feature/sensor_baudrate").text == std::optional<std::string>("256000"),
        "slow serial attribute did not refresh after 30 seconds");
  check(*next.properties.at("feature/sensor_acquisition_mode_available").text == "raw feature alternating",
        "session attribute incorrectly expired with slow reads");

  sensor.revision = "changed-config";
  next = observe(32);
  check(!first.verified_device_identity.empty() && first.verified_device_identity == next.verified_device_identity,
        "config revision changed physical device identity");
  check(*next.properties.at("feature/sensor_acquisition_mode_available").text == "feature",
        "configuration revision did not invalidate session metadata");

  // 保留旧目录以避免 inode 被立即复用，然后在同一路径创建新设备。
  fs::rename(feature, feature.parent_path() / "retired-device");
  feature_input(feature);
  write(feature / "sensor_acquisition_mode_available", "raw feature");
  write(feature / "sensor_baudrate", "115200");
  next = observe(33);
  check(!next.verified_device_identity.empty() && next.verified_device_identity != first.verified_device_identity,
        "replacement reused verified identity");
  check(*next.properties.at("feature/sensor_acquisition_mode_available").text == "raw feature",
        "same-path replacement reused stale session metadata");
  check(*next.properties.at("feature/sensor_baudrate").text == "115200",
        "replacement inherited previous device slow cache");

  // 消失后又以同一路径、同一目录恢复，也必须建立新的会话缓存。
  const auto feature_link = fixture.path / "iio" / feature.filename();
  fs::remove(feature_link);
  next = observe(34);
  check(!next.mapping && next.verified_device_identity.empty() && next.error && cache.empty(),
        "device disappearance retained the previous session cache");
  write(feature / "sensor_acquisition_mode_available", "alternating");
  fs::create_directory_symlink(feature, feature_link);
  next = observe(35);
  check(next.mapping &&
            next.properties.at("feature/sensor_acquisition_mode_available").text ==
                std::optional<std::string>("alternating"),
        "same-directory reconnect reused metadata from the old session");
}
} // namespace

int main() {
  try {
    verify_profiles();
    verify_sound_and_unsupported();
    verify_cache();
    std::cout << checks << " attribute checks passed (host fixture only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
