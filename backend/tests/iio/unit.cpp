#include "common/support.hpp"
#include "api/serialization.hpp"
#include "collector/collector.hpp"
#include "api/server.hpp"
#include "sensor/sensor.hpp"
#include "sensor/feature/feature.hpp"
#include "sensor/iio/device_io.hpp"

#include <cmath>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace edgesense;

namespace {
int checks = 0;
// 每次通过计数，失败抛异常，交给 main 统一报告。
void check(bool condition, const char *message) {
  if (!condition) throw std::runtime_error(message);
  ++checks;
}
// 浮点结果允许极小误差，避免直接用 == 比较计算结果。
void near(double actual, double expected) {
  check(std::abs(actual - expected) < 1e-9, "unit conversion mismatch");
}
// 以下写入只发生在测试临时目录，用普通文件模拟 sysfs 属性。
// attribute_text 是模拟节点内容，如 "2500" 或 "10"，函数补换行；不是要写到真实传感器的命令。
void write(const fs::path &path, const std::string &attribute_text) {
  fs::create_directories(path.parent_path());
  std::ofstream fixture_stream(path);
  fixture_stream << attribute_text << '\n';
  if (!fixture_stream) throw std::runtime_error("fixture write failed");
}
// RAII：构造时创建临时目录，正常返回或异常展开时自动清理。
struct TemporaryDirectory {
  fs::path path;
  TemporaryDirectory() {
    char pattern[] = "/tmp/edgesense-iio-tests-XXXXXX";
    const auto directory = ::mkdtemp(pattern);
    if (!directory) throw std::runtime_error("mkdtemp failed");
    path = directory;
  }
  ~TemporaryDirectory() { std::error_code ec; fs::remove_all(path, ec); }
};

// 模拟“物理父目录 + IIO 符号链接”，用于检查同型号设备的配对规则。
// parent 是临时目录末级名，如 "serial0-0"；name 是驱动 IIO 名，如 "ssf_mems_xyzs_sound"，不是型号 "xyzs"。
fs::path device(const fs::path &root, const std::string &parent,
                int index, const std::string &name) {
  const auto actual = root / "physical" / parent / ("iio:device" + std::to_string(index));
  write(actual / "name", name);
  fs::create_directories(root / "iio");
  fs::create_directory_symlink(actual, root / "iio" / actual.filename());
  return actual;
}
} // namespace

int main() {
  try {
    // 1. 单位转换、offset 顺序、非法数值和严格文本解析。
    near(convert_feature_value(2500, 10, 0, Unit::milli_celsius, Unit::celsius).data->output_value, 25);
    near(convert_feature_value(-500, 10, 0, Unit::milli_celsius, Unit::celsius).data->output_value, -5);
    near(convert_feature_value(100, 0.0980665, 0, Unit::acceleration, Unit::gravity).data->output_value, 1);
    near(convert_feature_value(100, 0.004788403, 0, Unit::acceleration, Unit::acceleration).data->output_value, 0.4788403);
    near(convert_feature_value(25, 0.00001, 0, Unit::velocity, Unit::millimetres_per_second).data->output_value, 0.25);
    near(convert_feature_value(3, 0.000001, 0, Unit::distance, Unit::micrometres).data->output_value, 3);
    const auto offset = convert_feature_value(2000, 10, 500, Unit::milli_celsius, Unit::celsius);
    near(offset.data->iio_value, 25000);
    near(offset.data->output_value, 25);
    check(!convert_feature_value(1, 1, 0, Unit::acceleration, Unit::velocity), "different dimensions accepted");
    check(!convert_feature_value(1, 1, 0, Unit::device_defined, Unit::device_defined), "custom acoustic unit guessed");
    check(!convert_feature_value(1, 0, 0, Unit::distance, Unit::distance), "zero scale accepted");
    check(!convert_feature_value(1, std::numeric_limits<double>::quiet_NaN(), 0, Unit::distance, Unit::distance), "NaN accepted");
    check(!convert_feature_value(1e308, 1e308, 0, Unit::distance, Unit::distance), "overflow accepted");
    check(*parse_integer("-500").data == -500, "signed parse failed");
    check(!parse_integer("25oops") && !parse_integer("9223372036854775808"), "invalid integer accepted");
    // 整数和浮点采用相同的严格格式；科学计数法的指数正号仍有效。
    const std::pair<const char *, double> decimal_cases[]{
        {"0.000010", 0.00001}, {"-0.25", -0.25}, {"0", 0},
        {"-0", -0.0}, {"1.25e+3", 1250}, {"1.25e-3", 0.00125}
    };
    for (const auto &decimal_case : decimal_cases) {
      const auto parsed_decimal = parse_decimal(decimal_case.first);
      check(static_cast<bool>(parsed_decimal), "valid decimal rejected");
      near(*parsed_decimal.data, decimal_case.second);
    }
    check(!parse_integer("+25"), "leading integer plus accepted");
    for (const auto *invalid_text : {"", "+1.2", " 1.2", "1.2 ", "1.2junk", "1,2",
                                    "nan", "inf", "-inf", "1e309", "1e-999"}) {
      const auto parsed_decimal = parse_decimal(invalid_text);
      check(!parsed_decimal && parsed_decimal.error &&
                parsed_decimal.error->code == "invalid_decimal",
            "invalid decimal did not return invalid_decimal");
    }

    // 2. 两只同型号设备编号故意不相邻，必须按父设备配对。
    TemporaryDirectory temporary;
    const auto first = device(temporary.path, "serial0-0", 8, "ssf_mems_xyzs");
    const auto second = device(temporary.path, "serial1-0", 2, "ssf_mems_xyzs");
    const auto raw = device(temporary.path, "serial0-0", 31, "ssf_mems_xyzs_raw");
    device(temporary.path, "serial1-0", 27, "ssf_mems_xyzs_raw");
    device(temporary.path, "spurious-parent", 51, "ssf_mems_xyz_sound");
    auto discovered = discover_devices(temporary.path / "iio");
    check(discovered && discovered.data->size() == 2, "same-model sensors merged");
    SensorConfig sensor{"sensor-1", "first", "RS485-1", "xyzs", "serial0-0"};
    auto selected = select_device(*discovered.data, sensor);
    check(selected && selected.data->feature_path == first && selected.data->raw_path == raw, "parent pairing failed");
    auto wrong_model = sensor;
    wrong_model.model = "xyz";
    check(select_device(*discovered.data, wrong_model).error->code == "model_mismatch", "model mismatch accepted");
    auto collision = *discovered.data;
    collision.push_back(collision.front());
    collision.back().parent = "/other/path/serial0-0";
    check(select_device(collision, sensor).error->code == "ambiguous_device", "ambiguous parent selected");
    auto absolute = sensor;
    absolute.parent = first.parent_path().string();
    check(static_cast<bool>(select_device(collision, absolute)), "absolute parent could not disambiguate");

    // 3. 合成特征输入，经 observe_sensor → 序列化验证值、单位和能力边界。
    write(first / "sensor_online", "1");
    write(first / "sensor_sample_age_ms", "10");
    write(first / "sensor_acquisition_mode", "feature");
    write(first / "sensor_acquisition_status", "connection=ready route=feature busy=0 manual_active=0 manual_pending=0 idle_reason=interval requested_mode=feature applied_mode=feature config_version=1 applied_config_version=1 config_pending=0 feature_valid=1");
    write(first / "in_temp_raw", "2500");
    write(first / "in_temp_scale", "10");
    write(first / "in_accel_x_rms_raw", "100");
    write(first / "in_accel_x_rms_scale", "0.0980665");
    write(first / "in_accel_x_high_freq_rms_raw", "200");
    write(first / "in_accel_x_high_freq_rms_scale", "0.01");
    write(first / "in_velocity_x_low_freq_rms_raw", "25");
    write(first / "in_velocity_x_low_freq_rms_scale", "0.00001");
    write(first / "in_count6_startup_flags_raw", "3");
    write(first / "in_count0_sound_rms_db_raw", "4500");
    write(first / "in_count0_sound_rms_db_scale", "0.01");
    auto sample = observe_sensor(temporary.path / "iio", sensor, 15000);
    near(sample.feature.measurements.at("temp").quantity->output_value, 25);
    near(sample.feature.measurements.at("accel_x_rms").quantity->output_value, 9.80665);
    near(sample.feature.measurements.at("accel_x_high_freq_rms").quantity->output_value, 2);
    near(sample.feature.measurements.at("velocity_x_low_freq_rms").quantity->output_value, 0.25);
    near(sample.feature.measurements.at("count6_startup_flags").quantity->output_value, 3);
    check(sample.feature.measurements.count("distance_x_peak_to_peak") == 0, "XYZ displacement channel leaked into XYZS");
    check(sample.feature.measurements.at("count0_sound_rms_db").error->code == "unit_unconfirmed", "sound conflict concealed");
    check(!sample.feature.measurements.at("accel_y_rms").quantity, "missing measurement replaced with zero");
    CollectionConfig config;
    config.iio_root = temporary.path / "iio";
    config.sensors = {sensor};
    auto telemetry = telemetry_json(config, 0, sample);
    check(!telemetry.contains("features") && telemetry.at("feature").at("coherent") == false, "sysfs round called coherent history");
    check(telemetry.at("feature").at("values").at("temp").at("iioValue") == 25000, "IIO native value missing");
    for (const auto &measurement_entry : telemetry.at("feature").at("values").items())
      check(measurement_entry.value().at("at") == sample.feature.estimated_sample_at, "shared feature time changed in telemetry");
    auto snapshot = snapshot_json(config, {sample});
    check(snapshot.at("sensors")[0].at("feature").at("values").at("count0_sound_rms_db").at("value").is_null(), "unconfirmed dB presented as physical sound");
    check(!snapshot.at("sensors")[0].contains("featureResult"), "unassessed called normal");
    check(!snapshot.at("sensors")[0].contains("configurationConfirmed"), "configuration falsely confirmed");

    // 独立 XYZ 夹具验证位移换算，防止型号拆分后误用 XYZS 通道。
    {
      TemporaryDirectory xyz_fixture;
      const auto xyz_feature_path = device(xyz_fixture.path, "serial0-0", 5, "ssf_mems_xyz");
      write(xyz_feature_path / "sensor_online", "1");
      write(xyz_feature_path / "sensor_sample_age_ms", "10");
      write(xyz_feature_path / "sensor_acquisition_mode", "feature");
    write(xyz_feature_path / "sensor_acquisition_status", "connection=ready route=feature busy=0 manual_active=0 manual_pending=0 idle_reason=interval requested_mode=feature applied_mode=feature config_version=1 applied_config_version=1 config_pending=0 feature_valid=1");
      write(xyz_feature_path / "in_temp_raw", "2500");
      write(xyz_feature_path / "in_temp_scale", "10");
      write(xyz_feature_path / "in_distance_x_peak_to_peak_raw", "3");
      write(xyz_feature_path / "in_distance_x_peak_to_peak_scale", "0.000001");
      SensorConfig xyz_config{"xyz-sensor", "XYZ fixture", "RS485-1", "xyz", "serial0-0"};
      const auto xyz_observation = observe_sensor(xyz_fixture.path / "iio", xyz_config, 15000);
      near(xyz_observation.feature.measurements.at("temp").quantity->output_value, 25);
      near(xyz_observation.feature.measurements.at("distance_x_peak_to_peak").quantity->output_value, 3);
      check(xyz_observation.feature.measurements.count("accel_x_high_freq_rms") == 0, "XYZS high-frequency channel leaked into XYZ");
      check(xyz_observation.feature.measurements.count("count0_sound_rms_db") == 0, "XYZS sound channel leaked into XYZ");
    }

    // 4. 缓存过期、坏值、超范围、有效零值和离线不能混淆。
    sample.feature.age_observed_at -= std::chrono::seconds(20);
    check(snapshot_json(config, {sample}).at("sensors")[0].at("feature").at("values").at("temp").at("value").is_null(), "stuck collector renews old data");
    write(first / "in_temp_raw", "not-a-number");
    sample = observe_sensor(config.iio_root, sensor, config.stale_after_ms);
    check(!sample.feature.measurements.at("temp").quantity, "invalid temperature accepted");
    write(first / "in_temp_raw", "70000");
    sample = observe_sensor(config.iio_root, sensor, config.stale_after_ms);
    check(sample.feature.measurements.at("temp").error->code == "invalid_raw_range", "out-of-range feature accepted");
    write(first / "in_temp_raw", "0");
    sample = observe_sensor(config.iio_root, sensor, config.stale_after_ms);
    near(sample.feature.measurements.at("temp").quantity->output_value, 0);
    write(first / "sensor_sample_age_ms", "60000");
    sample = observe_sensor(config.iio_root, sensor, config.stale_after_ms);
    check(!sample.feature.measurements.at("temp").quantity, "stale input accepted");
    write(first / "sensor_sample_age_ms", "0");
    write(first / "sensor_online", "broken");
    sample = observe_sensor(config.iio_root, sensor, config.stale_after_ms);
    check(sample.error && sample.error->code == "invalid_online_status", "invalid online state accepted");
    write(first / "sensor_online", "0");
    sample = observe_sensor(config.iio_root, sensor, config.stale_after_ms);
    check(!sample.feature.measurements.at("temp").quantity, "offline cached data accepted");

    // 5. 缺失、过大文本、目录和 FIFO 应返回错误，不能作为属性值读取。
    const auto missing = read_text_file(temporary.path / "missing");
    check(!missing && missing.error->code == "ENOENT", "read errno lost");
    write(temporary.path / "huge", std::string(65537, 'x'));
    check(read_text_file(temporary.path / "huge").error->code == "attribute_too_large", "text limit ignored");
    check(!read_text_file(temporary.path), "directory accepted as attribute");
    check(::mkfifo((temporary.path / "fifo").c_str(), 0600) == 0, "mkfifo failed");
    check(!read_text_file(temporary.path / "fifo"), "FIFO accepted as attribute");
    // 利用 sizeof 故意包含字符串字面量末尾 '\0'，复现 Linux 5.10 IIO sysfs 返回 "realtime\n\0" 的行为。
    const auto clock = temporary.path / "current_timestamp_clock";
    constexpr char padded_clock[] = "realtime\n";
    std::ofstream(clock, std::ios::binary).write(padded_clock, sizeof(padded_clock));
    const auto legacy_value = native_iio_sysfs().read_text(clock);
    check(legacy_value && *legacy_value.data == "realtime", "padded IIO clock rejected");
    check(!read_text_file(clock), "strict reader accepted a NUL");

    // 同步验证已打开描述符路径（read_text_fd）的 strict 与 newline_then_nul 语义一致。
    {
      const int fd_compat = ::open(clock.c_str(), O_RDONLY | O_CLOEXEC);
      check(fd_compat >= 0, "open padded clock failed");
      const auto fd_ok = read_text_fd(fd_compat, clock, TextTermination::newline_then_nul);
      ::close(fd_compat);
      check(fd_ok && *fd_ok.data == "realtime", "read_text_fd newline_then_nul rejected padded clock");
      const int fd_strict = ::open(clock.c_str(), O_RDONLY | O_CLOEXEC);
      check(fd_strict >= 0, "open padded clock for strict check failed");
      const auto fd_fail = read_text_fd(fd_strict, clock, TextTermination::strict);
      ::close(fd_strict);
      check(!fd_fail && fd_fail.error->code == "invalid_attribute", "read_text_fd strict accepted NUL");
    }

    const auto temperature = temporary.path / "in_temp_raw";
    constexpr char padded_temperature[] = "2500\n";
    std::ofstream(temperature, std::ios::binary).write(padded_temperature, sizeof(padded_temperature));
    const auto temperature_value = native_iio_sysfs().read_text(temperature);
    check(temperature_value && *temperature_value.data == "2500", "padded IIO attribute rejected");

    // 验证设备身份识别读取 name 时也复用同一 IIO sysfs 规则。
    {
      TemporaryDirectory padded_id_fixture;
      const auto padded_feature = device(padded_id_fixture.path, "serial0-0", 12, "ssf_mems_xyzs");
      constexpr char padded_name[] = "ssf_mems_xyzs\n";
      std::ofstream(padded_feature / "name", std::ios::binary).write(padded_name, sizeof(padded_name));
      DeviceMapping padded_mapping;
      padded_mapping.parent = fs::canonical(padded_feature).parent_path().string();
      padded_mapping.model = "xyzs";
      padded_mapping.feature_path = padded_feature;
      check(static_cast<bool>(native_iio_sysfs().sysfs_identity(padded_mapping)),
            "sysfs_identity rejected padded device name");
    }

    // 拒绝嵌入 NUL、多余连续 NUL、无换行尾随 NUL，以及仅 "\n\0" 的空属性。
    constexpr char corrupted_clock[] = "real\0time\n";
    std::ofstream(clock, std::ios::binary).write(corrupted_clock, sizeof(corrupted_clock));
    const auto embedded_nul = native_iio_sysfs().read_text(clock);
    check(!embedded_nul && embedded_nul.error->code == "invalid_attribute", "embedded NUL accepted in IIO clock");

    constexpr char double_nul_clock[] = "realtime\n\0";
    std::ofstream(clock, std::ios::binary).write(double_nul_clock, sizeof(double_nul_clock));
    const auto extra_nul = native_iio_sysfs().read_text(clock);
    check(!extra_nul && extra_nul.error->code == "invalid_attribute", "double trailing NUL accepted in IIO clock");

    constexpr char bare_nul_clock[] = "realtime";
    std::ofstream(clock, std::ios::binary).write(bare_nul_clock, sizeof(bare_nul_clock));
    const auto bare_nul = native_iio_sysfs().read_text(clock);
    check(!bare_nul && bare_nul.error->code == "invalid_attribute", "trailing NUL without newline accepted");

    constexpr char empty_line_nul[] = "\n";
    std::ofstream(clock, std::ios::binary).write(empty_line_nul, sizeof(empty_line_nul));
    const auto empty_nul = native_iio_sysfs().read_text(clock);
    check(!empty_nul && empty_nul.error->code == "empty_attribute", "empty line with trailing NUL accepted");

    // 6. 断开后重新发现编号；同一父设备出现重复角色时拒绝猜测。
    fs::remove(temporary.path / "iio" / first.filename());
    check(select_device(*discover_devices(config.iio_root).data, sensor).error->code == "missing_feature_device", "removed feature device retained");
    device(temporary.path, "serial0-0", 99, "ssf_mems_xyzs");
    check(select_device(*discover_devices(config.iio_root).data, sensor).data->feature_path.filename() == "iio:device99", "renumbered device not rediscovered");
    device(temporary.path, "serial0-0", 77, "ssf_mems_xyzs");
    check(select_device(*discover_devices(config.iio_root).data, sensor).error->code == "ambiguous_device", "duplicate role selected");

    // 7. 检查重复启停可回收线程；这不等同于真实串口或板端长测。
    Collector collector(config);
    collector.start();
    collector.stop();
    collector.start();
    collector.stop();
    check(collector.observations().size() == 1, "collector lifecycle failed");
    std::cout << checks << " checks passed (host fixture only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
