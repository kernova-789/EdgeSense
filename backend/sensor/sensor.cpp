#include "common/time.hpp"
#include "sensor/sensor.hpp"
#include "sensor/iio/attribute_reader.hpp"
#include "common/text.hpp"
#include "sensor/iio/acquisition_state.hpp"
#include "sensor/models/attributes.hpp"
#include "sensor/models/channels.hpp"
#include "sensor/feature/observe.hpp"
#include "sensor/sound/state.hpp"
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
    const auto iio_name_result = read_text_file(device_link / "name");
    if (!iio_name_result) continue;
    std::string model_name, role_name; // 识别结果，如 model_name="xyzs"、role_name="sound"；未匹配时为空；role 只取 feature/raw/sound。
    for (const auto *candidate_model : {"xyzs", "xyz"}) {
      const auto iio_base_name = std::string("ssf_mems_") + candidate_model;
      if (*iio_name_result.data == iio_base_name) { model_name = candidate_model; role_name = "feature"; }
      else if (*iio_name_result.data == iio_base_name + "_raw") { model_name = candidate_model; role_name = "raw"; }
      else if (*iio_name_result.data == iio_base_name + "_sound" &&
               model_supports_role(candidate_model, DeviceRole::sound)) {
        model_name = candidate_model; role_name = "sound";
      }
      if (!model_name.empty()) break;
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
DeviceObservation observe_sensor(const std::filesystem::path &iio_root,
    const SensorConfig &config, int stale_after_ms, AttributeCache *cache,
    std::chrono::steady_clock::time_point cache_now, std::optional<DeviceRole> route) {
  DeviceObservation result;
  const auto &specs = attributes_for_model(config.model);
  result.received_at = utc_now();
  const auto discovered = discover_devices(iio_root);
  if (!discovered) { if (cache) *cache = {}; result.error = discovered.error; return result; }
  const auto selected = select_device(*discovered.data, config);
  if (!selected) { if (cache) *cache = {}; result.error = selected.error; return result; }
  result.mapping = *selected.data;
  AttributeReader reader(*result.mapping, config.revision, specs,
                          result.properties, cache, cache_now);
  const auto online = reader.read("feature", "sensor_online");
  if (!online) result.error = online.error;
  else if (*online.data != "0" && *online.data != "1")
    result.error = Error{"invalid_online_status", "在线状态不是 0 或 1"};
  else result.online = *online.data == "1";
  const auto state = read_acquisition_snapshot(reader);
  if (state) result.acquisition = *state.data;
  else if (!result.error) result.error = state.error;
  if (!route || *route == DeviceRole::feature) {
    result.feature = observe_features(reader, feature_channels_for_model(config.model), result.online, stale_after_ms, state);
    if (result.feature.report.after_state) result.acquisition = result.feature.report.after_state;
  }
  if (!route || *route == DeviceRole::sound) {
    if (model_supports_role(config.model, DeviceRole::sound)) result.sound.status = observe_sound_status(reader);
    if (reader.supports("feature", "sensor_alternating_sound_en"))
      reader.read("feature", "sensor_alternating_sound_en");
  }
  reader.read_remaining(route);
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
} // namespace edgesense
