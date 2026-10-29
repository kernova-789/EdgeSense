#include "sensor/sensor.hpp"

#include "sensor/channels.hpp"
#include "sensor/units.hpp"
#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <fcntl.h>
#include <locale>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace edgesense {
namespace {
// 构造失败 Result<T>：data 无值，error 保存业务原因及可选 errno。
template <typename T> Result<T> failure(std::string error_code, std::string error_message,
                                      int system_errno = 0) {
  return {std::nullopt, Error{std::move(error_code), std::move(error_message), system_errno}};
}

// 只去掉首尾的空格、制表符和换行，不修改中间内容。
std::string trim(std::string attribute_text) {
  const auto first_non_whitespace = attribute_text.find_first_not_of(" \t\r\n");
  if (first_non_whitespace == std::string::npos) return {};
  return attribute_text.substr(
      first_non_whitespace,
      attribute_text.find_last_not_of(" \t\r\n") - first_non_whitespace + 1);
}

// 将常见 errno 映射为稳定名称；未列出的错误仍保留其数字编号。
const char *errno_code(int system_errno) {
  switch (system_errno) {
  case ENOENT: return "ENOENT";
  case ENODEV: return "ENODEV";
  case ENODATA: return "ENODATA";
  case EACCES: return "EACCES";
  case EBUSY: return "EBUSY";
  case EINTR: return "EINTR";
  case ETIMEDOUT: return "ETIMEDOUT";
  default: return "io_error";
  }
}

} // namespace

// 读取有长度上限的文本，返回原始错误；也供配置文件读取复用。
Result<std::string> read_attribute(const std::filesystem::path &attribute_path) {
  // :: 指定全局 Linux 函数；只读、exec 时关闭。O_NONBLOCK 不等于读取超时。
  const int file_descriptor = ::open(attribute_path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (file_descriptor < 0) {
    // 后续函数可能改变 errno，先保存本次失败编号。
    const int system_errno = errno;
    return failure<std::string>(errno_code(system_errno), attribute_path.string() + ": " +
        std::error_code(system_errno, std::generic_category()).message(), system_errno);
  }
  // 局部 RAII 对象：函数提前返回或抛异常，也会自动关闭 fd。
  struct FileDescriptorGuard {
    int owned_fd; // 由这个守卫负责关闭的文件描述符。
    ~FileDescriptorGuard() { ::close(owned_fd); }
  } descriptor_guard{file_descriptor};
  struct stat file_info{};
  // fstat 将文件状态写入 file_info，成功返回 0；S_ISREG 检查是否为普通文件。
  // || 短路：fstat 失败时，不再检查尚不可用的 st_mode。
  if (::fstat(file_descriptor, &file_info) != 0 || !S_ISREG(file_info.st_mode))
    return failure<std::string>("invalid_attribute", "属性必须为普通文件：" + attribute_path.string());
  std::string attribute_text;
  // 文本按 4096 字节分块读取，与原始采样点数量无关。
  std::array<char, 4096> read_buffer{};
  for (;;) {
    const auto bytes_read = ::read(file_descriptor, read_buffer.data(), read_buffer.size());
    if (bytes_read < 0) {
      const int system_errno = errno;
      if (system_errno == EINTR) continue; // 只重试被中断的读取，不重发触发/写命令。
      return failure<std::string>(errno_code(system_errno), attribute_path.string() + ": " +
          std::error_code(system_errno, std::generic_category()).message(), system_errno);
    }
    if (bytes_read == 0) break; // EOF：文本已读完；正数才表示本次取得的字节数。
    // bytes_read 已确认为正，再转为 size_t；追加前限制总文本不超过 64 KiB。
    if (attribute_text.size() + static_cast<std::size_t>(bytes_read) > 65536)
      return failure<std::string>("attribute_too_large", "属性超过 64 KiB 上限");
    attribute_text.append(read_buffer.data(), static_cast<std::size_t>(bytes_read)); // 按实际字节数追加。
  }
  // 拒绝内容中的 NUL 字节；它不是文本字符 '0'。
  if (attribute_text.find('\0') != std::string::npos)
    return failure<std::string>("invalid_attribute", "文本包含 NUL");
  attribute_text = trim(std::move(attribute_text)); // 去首尾空白；全空白文本也视为无效。
  if (attribute_text.empty()) return failure<std::string>("empty_attribute", "属性为空：" + attribute_path.string());
  return {std::move(attribute_text), std::nullopt}; // 成功：文本交给 Result，error 无值。
}

// 严格解析完整的十进制整数；不接受溢出或 "2500abc" 这样的尾随内容。
Result<std::int64_t> parse_integer(const std::string &number_text) {
  std::int64_t integer_value = 0;
  // 解析整段文本；数字写入 integer_value，parse_status 保存状态和停止位置。
  const auto parse_status = std::from_chars(number_text.data(), number_text.data() + number_text.size(), integer_value);
  // ec == std::errc{} 表示无转换错误；ptr == 末尾表示整个文本都被解析。
  if (number_text.empty() || parse_status.ec != std::errc{} ||
      parse_status.ptr != number_text.data() + number_text.size())
    return failure<std::int64_t>("invalid_integer", "不是有效的十进制整数");
  return {integer_value, std::nullopt};
}

// 用字符串输入流解析有限浮点数，并拒绝未消费完的文本。
Result<double> parse_decimal(const std::string &number_text) {
  // istringstream 的输入来自字符串；classic 固定为 C locale 的数值格式。
  std::istringstream number_stream(number_text);
  number_stream.imbue(std::locale::classic()); // 只设置当前流，不修改全局 locale。
  double decimal_value = 0;
  number_stream >> std::noskipws >> decimal_value; // 不自动跳过空白；正常输入已由 trim 清理。
  // 提取成功、到达文本末尾且结果有限，才接受该数值。
  if (number_text.empty() || number_stream.fail() || !number_stream.eof() || !std::isfinite(decimal_value))
    return failure<double>("invalid_decimal", "不是有限的十进制数");
  return {decimal_value, std::nullopt};
}

// 扫描支持的 IIO 实例，解析符号链接后按实际父路径配对各角色。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root) {
  std::error_code filesystem_error;
  const auto directory_entries = std::filesystem::directory_iterator(iio_root, filesystem_error);
  if (filesystem_error)
    return failure<std::vector<DeviceMapping>>(
        "discovery_failed", filesystem_error.message(), filesystem_error.value());
  std::map<std::string, DeviceMapping> devices_by_parent; // 完整父路径 → 同一物理实例。
  std::size_t entry_count = 0;
  for (auto entry_iterator = directory_entries;
       entry_iterator != std::filesystem::directory_iterator{};
       entry_iterator.increment(filesystem_error)) {
    if (filesystem_error) break;
    if (++entry_count > 1024) return failure<std::vector<DeviceMapping>>("too_many_devices", "IIO 目录项超过上限");
    const auto device_link = entry_iterator->path();
    const auto entry_name = device_link.filename().string();
    // 只处理 iio:device 后紧跟数字的目录项，避免误认其他文件。
    if (entry_name.rfind("iio:device", 0) != 0) continue;
    const auto device_number = entry_name.substr(10);
    if (device_number.empty() || device_number.find_first_not_of("0123456789") != std::string::npos) continue;
    const auto iio_name_result = read_attribute(device_link / "name");
    if (!iio_name_result) continue;
    std::string model_name, role_name;
    for (const auto *candidate_model : {"xyzs", "xyz"}) {
      const auto iio_base_name = std::string("ssf_mems_") + candidate_model;
      if (*iio_name_result.data == iio_base_name) { model_name = candidate_model; role_name = "feature"; }
      if (*iio_name_result.data == iio_base_name + "_raw") { model_name = candidate_model; role_name = "raw"; }
      if (*iio_name_result.data == iio_base_name + "_sound") { model_name = candidate_model; role_name = "sound"; }
    }
    if (model_name.empty()) continue;
    const auto actual_device_path = std::filesystem::canonical(device_link, filesystem_error); // 解析实际路径和符号链接。
    if (filesystem_error)
      return failure<std::vector<DeviceMapping>>(
          "discovery_failed", filesystem_error.message(), filesystem_error.value());
    const auto parent_path = actual_device_path.parent_path().string();
    auto &device_mapping = devices_by_parent[parent_path]; // 键不存在时创建；引用直接修改 map 中的对象。
    if (!device_mapping.model.empty() && device_mapping.model != model_name)
      device_mapping.error = Error{"ambiguous_device", "同一父设备出现不同型号"};
    device_mapping.parent = parent_path;
    device_mapping.model = model_name;
    // 引用绑定到本角色对应的路径成员，不复制出另一份独立路径。
    auto &role_path = role_name == "feature" ? device_mapping.feature_path :
        role_name == "raw" ? device_mapping.raw_path : device_mapping.sound_path;
    if (!role_path.empty()) device_mapping.error = Error{"ambiguous_device", "同一父设备出现重复 IIO 角色"};
    role_path = actual_device_path;
  }
  if (filesystem_error)
    return failure<std::vector<DeviceMapping>>(
        "discovery_failed", filesystem_error.message(), filesystem_error.value());
  std::vector<DeviceMapping> device_list;
  for (const auto &parent_entry : devices_by_parent) device_list.push_back(parent_entry.second);
  return {std::move(device_list), std::nullopt};
}

// 按配置选择唯一实例，并核对型号及 feature 角色是否存在。
Result<DeviceMapping> select_device(const std::vector<DeviceMapping> &discovered_devices,
                                    const SensorConfig &sensor_config) {
  std::vector<DeviceMapping> matching_devices;
  const std::filesystem::path configured_parent(sensor_config.parent);
  for (const auto &device_mapping : discovered_devices) {
    const std::filesystem::path actual_parent(device_mapping.parent);
    // 绝对路径比较完整父路径；简称比较末级名称。lexically_normal 不解析链接。
    const bool parent_matches = configured_parent.is_absolute()
        ? actual_parent.lexically_normal() == configured_parent.lexically_normal()
        : actual_parent.filename() == configured_parent;
    if (parent_matches) matching_devices.push_back(device_mapping);
  }
  if (matching_devices.empty()) return failure<DeviceMapping>("device_not_found", "未找到配置的物理父设备");
  if (matching_devices.size() != 1) return failure<DeviceMapping>("ambiguous_device", "父设备名称不唯一，请使用完整路径");
  const auto &device_mapping = matching_devices.front();
  if (device_mapping.error) return {std::nullopt, device_mapping.error};
  if (device_mapping.model != sensor_config.model) return failure<DeviceMapping>("model_mismatch", "配置型号与驱动实例不符");
  if (device_mapping.feature_path.empty()) return failure<DeviceMapping>("missing_feature_device", "物理实例缺少特征 IIO 设备");
  return {device_mapping, std::nullopt};
}

// 完成一轮观察：发现 → 选择 → 读取/解析 → 换算；定时与线程由 Collector 管理。
Observation observe_sensor(const std::filesystem::path &iio_root,
                           const SensorConfig &sensor_config, int stale_after_ms) {
  Observation observation;
  observation.received_at = utc_now();
  observation.age_observed_at = std::chrono::steady_clock::now();
  const auto discovery_result = discover_devices(iio_root);
  if (!discovery_result) { observation.error = discovery_result.error; return observation; }
  const auto selection_result = select_device(*discovery_result.data, sensor_config);
  if (!selection_result) { observation.error = selection_result.error; return observation; }
  observation.mapping = *selection_result.data;
  // 按引用捕获 observation；每次读取同时留下属性文本、尝试时间和错误。
  const auto read_and_record_attribute = [&](const std::filesystem::path &device_path,
                                             const std::string &device_role,
                                             const std::string &attribute_path) -> Result<std::string> {
    auto attribute_result = read_attribute(device_path / attribute_path); // 路径的 / 是拼接，不是数值除法。
    observation.attributes[device_role + "/" + attribute_path] = {
        attribute_result.data, utc_now(), attribute_result.error};
    return attribute_result;
  };
  const auto feature_device_path = selection_result.data->feature_path;
  const auto online_attribute = read_and_record_attribute(feature_device_path, "feature", "sensor_online");
  observation.online = online_attribute && *online_attribute.data == "1";
  if (!online_attribute) observation.error = online_attribute.error;
  else if (*online_attribute.data != "0" && *online_attribute.data != "1")
    observation.error = Error{"invalid_online_status", "在线状态不是 0 或 1"};
  const auto age_attribute = read_and_record_attribute(feature_device_path, "feature", "sensor_sample_age_ms");
  // 单调时钟用于计算年龄增长；系统时钟用于估算 UTC，不是硬件采样时间戳。
  observation.age_observed_at = std::chrono::steady_clock::now();
  const auto age_read_wall_time = std::chrono::system_clock::now();
  if (age_attribute) {
    const auto parsed_age = parse_integer(*age_attribute.data);
    if (parsed_age && *parsed_age.data >= 0 && *parsed_age.data <= 86400000)
      observation.sample_age_ms = static_cast<std::uint64_t>(*parsed_age.data); // 确认非负后再转无符号。
    else observation.error = Error{"invalid_sample_age", "样本年龄无效或超过一天"};
  }
  const auto mode_attribute = read_and_record_attribute(feature_device_path, "feature", "sensor_acquisition_mode");
  if (mode_attribute && (*mode_attribute.data == "feature" ||
                         *mode_attribute.data == "raw" ||
                         *mode_attribute.data == "alternating"))
    observation.acquisition_mode = *mode_attribute.data;
  else if (!observation.error)
    observation.error = mode_attribute.error ? mode_attribute.error :
        std::optional<Error>(Error{"invalid_acquisition_mode", "驱动采集模式无效"});
  // 以下属性主要供状态展示；读取失败也保留到 attributes，不伪造读回值。
  for (const auto *attribute_name : {"sensor_poll_interval_ms", "sensor_raw_batch_samples",
                                    "sensor_raw_batch_samples_available", "current_timestamp_clock",
                                    "sensor_baudrate_available", "sensor_sampling_rate_index_available"})
    read_and_record_attribute(feature_device_path, "feature", attribute_name);
  if (!selection_result.data->raw_path.empty()) {
    for (const auto *attribute_name : {"raw_active", "raw_publishing", "raw_sampling_frequency",
                                      "raw_batch_samples", "raw_sequence_gaps", "raw_crc_errors",
                                      "raw_buffer_drops", "buffer/enable", "current_timestamp_clock"})
      read_and_record_attribute(selection_result.data->raw_path, "raw", attribute_name);
    const auto &raw_active_attribute = observation.attributes.at("raw/raw_active");
    // 仅推断路线，不证明批次完整。
    if (raw_active_attribute.text && *raw_active_attribute.text == "1")
      observation.acquisition_phase = "raw";
  }
  if (observation.acquisition_mode == "raw") observation.acquisition_phase = "raw";
  if (observation.sample_age_ms)
    observation.feature_at = iso_time(age_read_wall_time -
                                     std::chrono::milliseconds(*observation.sample_age_ms));
  // optional 的布尔判断表示“有值”，因此 sample_age_ms == 0 仍可视为新鲜。
  const bool inputs_fresh = !observation.error && observation.online && observation.sample_age_ms &&
      *observation.sample_age_ms < static_cast<std::uint64_t>(stale_after_ms);
  for (const auto &channel_spec : channels_for_model(sensor_config.model)) {
    Measurement measurement;
    const auto attribute_base = "in_" + channel_spec.key; // 如 temp → in_temp，再拼 _raw/_scale/_offset。
    const auto raw_attribute = read_and_record_attribute(feature_device_path, "feature", attribute_base + "_raw");
    if (!raw_attribute) measurement.error = raw_attribute.error;
    else {
      const auto parsed_raw = parse_integer(*raw_attribute.data);
      measurement.raw = parsed_raw.data;
      measurement.error = parsed_raw.error;
      if (parsed_raw) {
        // 当前驱动特征编码：温度 s16、标志 u8、其余 u16，不是物理量范围。
        const auto minimum_raw = channel_spec.key == "temp" ? -32768 : 0;
        const auto maximum_raw = channel_spec.key == "temp" ? 32767 :
            channel_spec.key == "count6_startup_flags" ? 255 : 65535;
        if (*parsed_raw.data < minimum_raw || *parsed_raw.data > maximum_raw)
          measurement.error = Error{"invalid_raw_range", "原始特征超出该通道的扫描位宽范围"};
      }
    }
    if (channel_spec.has_scale) {
      const auto scale_attribute = read_and_record_attribute(feature_device_path, "feature", attribute_base + "_scale");
      if (!scale_attribute) measurement.error = scale_attribute.error;
      else {
        const auto parsed_scale = parse_decimal(*scale_attribute.data);
        measurement.scale = parsed_scale.data;
        if (!parsed_scale) measurement.error = parsed_scale.error;
      }
    } else measurement.scale = 1.0; // 位字段无 scale，按比例 1 保留数值。
    // 只有可选 offset 属性不存在时按 0；权限或其他读取错误仍阻止换算。
    const auto offset_attribute = read_and_record_attribute(feature_device_path, "feature", attribute_base + "_offset");
    if (offset_attribute) {
      const auto parsed_offset = parse_decimal(*offset_attribute.data);
      measurement.offset = parsed_offset.data;
      if (!parsed_offset) measurement.error = parsed_offset.error;
    } else if (offset_attribute.error->system_errno == ENOENT) measurement.offset = 0.0;
    else measurement.error = offset_attribute.error;
    if (!inputs_fresh) measurement.error = Error{"input_unavailable", "设备离线、无有效样本年龄或输入已过期"};
    // 这是当前后端的暂缓策略，不表示驱动没有提供自定义单位定义。
    if (channel_spec.iio_unit == Unit::device_defined)
      measurement.error = Error{"unit_unconfirmed", "该自定义通道的物理单位/比例尚未确认；保留 raw/scale，物理值待确认"};
    // optional 只检查有无内容；有效的 raw=0、offset=0 都能进入换算。
    if (!measurement.error && measurement.raw && measurement.scale && measurement.offset) {
      const auto conversion_result = convert_raw(static_cast<double>(*measurement.raw), *measurement.scale,
                                                  *measurement.offset, channel_spec.iio_unit,
                                                  channel_spec.output_unit);
      measurement.quantity = conversion_result.data;
      measurement.error = conversion_result.error;
    }
    observation.measurements[channel_spec.key] = std::move(measurement); // 将本通道结果交给本轮观察。
  }
  // 逐项 sysfs 读取不是同步特征历史；一致记录需后续接入 feature buffer。
  observation.received_at = utc_now();
  return observation;
}

} // namespace edgesense
