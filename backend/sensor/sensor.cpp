#include "common/support.hpp"
#include "sensor/sensor.hpp"
#include "sensor/detail.hpp"
#include "sensor/iio.hpp"
#include "sensor/waveform.hpp"
#include "sensor/catalog.hpp"
#include <algorithm>
namespace edgesense {
// 扫描支持的 IIO 实例，解析符号链接后按实际父路径配对各角色。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root) {
  std::error_code filesystem_error;
  const auto directory_entries = std::filesystem::directory_iterator(iio_root, filesystem_error);
  if (filesystem_error)
    return failure<std::vector<DeviceMapping>>(
        "discovery_failed", filesystem_error.message(), filesystem_error.value());
  std::map<std::string, DeviceMapping> devices_by_parent; // 键为 canonical 物理父路径，示意 "/sys/devices/platform/serial0/serial0-0"；同父设备的各 IIO 角色放入同一映射。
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
    const auto iio_name_result = native_iio_sysfs().read_text(device_link / "name");
    if (!iio_name_result) continue;
    const auto matched_device = match_iio_device(*iio_name_result.data);
    if (!matched_device) continue;
    const auto &[model_name, matched_role] = *matched_device;
    const auto actual_device_path = std::filesystem::canonical(device_link, filesystem_error);
    if (filesystem_error == std::errc::no_such_file_or_directory ||
        filesystem_error == std::errc::not_a_directory) {
      filesystem_error.clear();
      continue; // 端点可能在枚举过程中注销，继续观察其他传感器。
    }
    if (filesystem_error)
      return failure<std::vector<DeviceMapping>>(
          "discovery_failed", filesystem_error.message(), filesystem_error.value());
    const auto parent_path = actual_device_path.parent_path().string();
    auto &device_mapping = devices_by_parent[parent_path]; // 键不存在时创建；引用直接修改 map 中的对象。
    if (!device_mapping.model.empty() && device_mapping.model != model_name)
      device_mapping.error = Error{"ambiguous_device", "同一父设备出现不同型号"};
    device_mapping.parent = parent_path;
    device_mapping.model = model_name;
    auto &endpoint = role_path(device_mapping, matched_role);
    if (!endpoint.empty()) device_mapping.error = Error{"ambiguous_device", "同一父设备出现重复 IIO 角色"};
    endpoint = actual_device_path;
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
DeviceObservation observe_sensor(const std::filesystem::path &iio_root,
    const SensorConfig &config, int stale_after_ms, AttributeCache *cache) {
  DeviceObservation result;
  const auto &specs = attributes_for_model(config.model);
  result.received_at = utc_now();
  const auto discovered = discover_devices(iio_root);
  if (!discovered) { if (cache) *cache = {}; result.error = discovered.error; return result; }
  const auto selected = select_device(*discovered.data, config);
  if (!selected) { if (cache) *cache = {}; result.error = selected.error; return result; }
  result.mapping = *selected.data;
  AttributeReader reader(*result.mapping, config.revision, specs,
                          result.properties, cache);
  const auto online = reader.read(DeviceRole::feature, "sensor_online");
  if (!online) result.error = online.error;
  else if (*online.data != "0" && *online.data != "1")
    result.error = Error{"invalid_online_status", "在线状态不是 0 或 1"};
  else result.online = *online.data == "1";
  const auto state = reader.acquisition_snapshot();
  if (state) result.acquisition = *state.data;
  else if (!result.error) result.error = state.error;
  result.feature = observe_features(reader, feature_channels_for_model(config.model), result.online, stale_after_ms, state);
  if (result.feature.report.after_state) result.acquisition = result.feature.report.after_state;
  for (const auto role : waveform_roles)
    if (model_supports_role(config.model, role)) result.waveform(role).status = observe_waveform_status(reader, role);
  reader.read_remaining(AttributeScope::telemetry);
  const auto identity = reader.verified_device_identity();
  if (identity) {
    result.verified_device_identity = *identity.data;
  } else {
    if (cache) *cache = {};
    // 端点在观察中改变时，整轮读回都无法归属到同一实例。
    result = {};
    result.error = identity.error;
    result.feature.report.error = identity.error;
    result.feature.report.phase = OperationPhase::failed;
  }
  result.received_at = utc_now();
  return result;
}
Result<AttributeObservations> read_control_attributes(const DeviceMapping &mapping,
                                                      const std::string &expected_identity) {
  AttributeObservations attributes;
  AttributeReader reader(mapping, {}, attributes_for_model(mapping.model), attributes, nullptr);
  const auto before = reader.verified_device_identity();
  if (!before) return failure<AttributeObservations>(*before.error);
  if (*before.data != expected_identity)
    return failure<AttributeObservations>("device_changed", "读回设置前设备身份已变化");
  reader.read_remaining(AttributeScope::control);
  const auto after = reader.verified_device_identity();
  if (!after) return failure<AttributeObservations>(*after.error);
  std::optional<Error> failure_reason;
  for (const auto &[key, attribute] : attributes) {
    if (attribute.text && !attribute.error) return {std::move(attributes), std::nullopt};
    if (attribute.error && (!failure_reason ||
        (failure_reason->system_errno == ENOENT && attribute.error->system_errno != ENOENT))) {
      failure_reason = *attribute.error;
      failure_reason->message = "整轮控制属性读回失败，" + key + "：" + failure_reason->message;
    }
  }
  if (failure_reason) return failure<AttributeObservations>(std::move(*failure_reason));
  return {std::move(attributes), std::nullopt};
}

bool device_identity_matches(const DeviceMapping &mapping, const std::string &expected_identity) {
  const auto current = native_iio_sysfs().sysfs_identity(mapping);
  return current && *current.data == expected_identity;
}

SensorObserver::SensorObserver() : cache_(std::make_unique<AttributeCache>()) {}
SensorObserver::~SensorObserver() = default;

DeviceObservation SensorObserver::observe(const std::filesystem::path &iio_root, const SensorConfig &config,
                                           int stale_after_ms) {
  return observe_sensor(iio_root, config, stale_after_ms, cache_.get());
}

Result<DeviceRole> validate_waveform_request(const OperationRequest &request) {
  for (const auto role : waveform_roles) {
    if (request.attribute_key != attribute_key(DeviceRole::feature, waveform_route(role).trigger)) continue;
    const auto &value = request.requested_value;
    if ((role == DeviceRole::sound && value == "1") || (role == DeviceRole::raw && value == "default"))
      return {role, std::nullopt};
    if (role == DeviceRole::raw) {
      const auto count = parse_integer(value);
      if (count && raw_sample_count_valid(*count.data)) return {role, std::nullopt};
    }
    return failure<DeviceRole>("invalid_request", "声音触发值为 1，振动为 default 或 1024 至 32768 之间的二次幂");
  }
  return failure<DeviceRole>("operation_not_implemented", "当前开放振动和声音单批采集");
}

std::optional<Error> waveform_readiness_error(const DeviceObservation &device, DeviceRole role,
    const SensorConfig &sensor, const CollectionConfig &config, bool in_progress) {
  if (!model_supports_role(sensor.model, role))
    return Error{"model_not_supported", "当前型号不支持该波形采集"};
  if (!config.capture_enabled(role))
    return Error{std::string(device_role_name(role)) + "_capture_disabled", "配置尚未启用该路线采集"};
  if (device.waveform(role).cleanup_required) return Error{"cleanup_required", "该路线 Buffer 清理未确认"};
  if (!device.mapping || role_path(*device.mapping, role).empty())
    return Error{"device_missing", "尚未发现该路线 IIO 设备"};
  return waveform_capture_precondition(device, role, in_progress);
}

WaveformCaptureOutcome capture_waveform(const DeviceMapping &mapping, const DeviceOperation &task,
    const std::atomic<bool> &stopping, const std::string &expected_identity,
    const CaptureDeadlineObserver &on_deadline) {
  auto io = make_native_iio_io(task.report.route);
  return capture_waveform(*io, mapping, task, stopping, expected_identity, on_deadline);
}

} // namespace edgesense
