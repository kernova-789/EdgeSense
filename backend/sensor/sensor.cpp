#include "common/support.hpp"
#include "sensor/sensor.hpp"
#include "sensor/catalog/catalog.hpp"
#include "sensor/iio/device_io.hpp"
#include "sensor/iio/iio.hpp"
#include "sensor/feature/feature.hpp"
#include "sensor/settings/settings.hpp"
#include "sensor/waveform/waveform.hpp"
#include <algorithm>

namespace edgesense {

// 扫描支持的 IIO 实例，解析符号链接后按实际父路径配对各角色。
Result<std::vector<DeviceMapping>> discover_devices(const std::filesystem::path &iio_root) {
  std::error_code filesystem_error;
  const auto directory_entries = std::filesystem::directory_iterator(iio_root, filesystem_error);
  if (filesystem_error)
    return failure<std::vector<DeviceMapping>>(
        "discovery_failed", filesystem_error.message(), filesystem_error.value());
  std::map<std::string, DeviceMapping> devices_by_parent;
  std::size_t entry_count = 0;
  for (auto entry_iterator = directory_entries;
       entry_iterator != std::filesystem::directory_iterator{};
       entry_iterator.increment(filesystem_error)) {
    if (filesystem_error) break;
    if (++entry_count > 1024) return failure<std::vector<DeviceMapping>>("too_many_devices", "IIO 目录项超过上限");
    const auto device_link = entry_iterator->path();
    const auto entry_name = device_link.filename().string();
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
      continue;
    }
    if (filesystem_error)
      return failure<std::vector<DeviceMapping>>(
          "discovery_failed", filesystem_error.message(), filesystem_error.value());
    const auto parent_path = actual_device_path.parent_path().string();
    auto &device_mapping = devices_by_parent[parent_path];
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
  result.firmware_update.supported = model_supports_ota(config.model);
  if (!result.firmware_update.supported)
    result.firmware_update.unavailable = Error{"model_not_supported", "当前型号不支持 OTA 固件升级"};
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
    if (model_supports_role(config.model, role)) observe_waveform_telemetry(reader, role, result.waveform(role));
  reader.read_remaining(AttributeScope::telemetry);
  const auto identity = reader.verified_device_identity();
  if (identity) {
    result.verified_device_identity = *identity.data;
  } else {
    if (cache) *cache = {};
    result = {};
    result.firmware_update.supported = model_supports_ota(config.model);
    if (!result.firmware_update.supported)
      result.firmware_update.unavailable = Error{"model_not_supported", "当前型号不支持 OTA 固件升级"};
    result.error = identity.error;
    result.feature.report.error = identity.error;
    result.feature.report.phase = OperationPhase::failed;
  }
  result.received_at = utc_now();
  return result;
}

Result<AttributeObservations> read_control_attributes(const DeviceMapping &mapping,
                                                      const std::string &expected_identity,
                                                      const std::function<bool()> &should_abort) {
  AttributeObservations attributes;
  AttributeReader reader(mapping, {}, attributes_for_model(mapping.model), attributes, nullptr);
  const auto before = reader.verified_device_identity();
  if (!before) return failure<AttributeObservations>(*before.error);
  if (*before.data != expected_identity)
    return failure<AttributeObservations>("device_changed", "读回设置前设备身份已变化");
  if (!reader.read_remaining(AttributeScope::control, should_abort))
    return failure<AttributeObservations>("control_refresh_aborted", "让位于待执行设备任务");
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

OperationTargetKind classify_operation_target(const OperationRequest &request) {
  if (!request.settings.empty()) {
    for (const auto &[key, _] : request.settings) {
      const auto kind = classify_setting_key(key);
      if (kind == SettingKeyClassification::firmware_update) return OperationTargetKind::firmware_update;
      if (kind != SettingKeyClassification::configurable) return OperationTargetKind::unsupported;
    }
    return OperationTargetKind::configuration;
  }
  if (request.attribute_key == "feature/sensor_feature_capture") return OperationTargetKind::feature_capture;
  if (request.attribute_key == "feature/sensor_raw_capture") return OperationTargetKind::raw_capture;
  if (request.attribute_key == "feature/sensor_sound_capture") return OperationTargetKind::sound_capture;
  const auto setting_kind = classify_setting_key(request.attribute_key);
  if (setting_kind == SettingKeyClassification::firmware_update) return OperationTargetKind::firmware_update;
  if (setting_kind == SettingKeyClassification::configurable) return OperationTargetKind::configuration;
  return OperationTargetKind::unsupported;
}

Result<ValidatedOperation> validate_operation_request(const OperationRequest &request) {
  if (!request.settings.empty()) {
    if ((!request.attribute_key.empty() && request.attribute_key != "configuration") ||
        !request.requested_value.empty())
      return failure<ValidatedOperation>("invalid_request", "组合配置请求不能同时混用单项 key/value");
    auto plan = validate_configuration_settings(request.settings);
    if (!plan) return failure<ValidatedOperation>(*plan.error);
    return {ValidatedOperation{OperationKind::configuration, plan.data->primary_role,
                               std::move(plan.data->settings), plan.data->uses_serial,
                               plan.data->pauses_waveform_stream, plan.data->touched_roles},
            std::nullopt};
  }

  if (request.attribute_key == "feature/sensor_feature_capture") {
    if (request.requested_value != "1")
      return failure<ValidatedOperation>("invalid_request", "特征单次采集触发值必须为 1");
    return {ValidatedOperation{OperationKind::feature_capture, DeviceRole::feature, {}, false, {}, {true, false, false}}, std::nullopt};
  }

  if (request.attribute_key == "feature/sensor_raw_capture" ||
      request.attribute_key == "feature/sensor_sound_capture") {
    const auto route = validate_waveform_request(request);
    if (!route) return failure<ValidatedOperation>(*route.error);
    return {ValidatedOperation{OperationKind::batch_capture, *route.data, {}, false, {},
                               {true, *route.data == DeviceRole::raw, *route.data == DeviceRole::sound}}, std::nullopt};
  }

  if (request.attribute_key == "feature/sensor_firmware_update")
    return failure<ValidatedOperation>("firmware_update_disabled", "OTA 固件升级尚未开放");

  if (classify_setting_key(request.attribute_key) == SettingKeyClassification::configurable) {
    auto plan = validate_configuration_settings({{request.attribute_key, request.requested_value}});
    if (!plan) return failure<ValidatedOperation>(*plan.error);
    return {ValidatedOperation{OperationKind::configuration, plan.data->primary_role,
                               std::move(plan.data->settings), plan.data->uses_serial,
                               plan.data->pauses_waveform_stream, plan.data->touched_roles},
            std::nullopt};
  }

  return failure<ValidatedOperation>("operation_not_implemented", "不支持所请求的设备操作");
}

bool device_selects_automatic_waveform(const DeviceObservation &device, DeviceRole role) {
  if (role == DeviceRole::feature || !device.mapping || !device.online || !device.acquisition) return false;
  if (device.waveform(role).cleanup_required || role_path(*device.mapping, role).empty()) return false;
  const auto &state = device.acquisition->state;
  if (state.connection != "ready" || state.idle_reason == "firmware_blocked") return false;
  std::optional<std::string> alternating;
  const auto key = attribute_key(DeviceRole::feature, waveform_route(role).alternating_enable);
  const auto found = device.properties.find(key);
  if (found != device.properties.end() && !found->second.error) alternating = found->second.text;
  return schedule_selects_waveform_automatic(state, role, alternating);
}

bool device_retaining_waveform_stream(const DeviceObservation &device, DeviceRole role) {
  if (device_selects_automatic_waveform(device, role)) return true;
  if (role == DeviceRole::feature || !device.online || !device.acquisition) return false;
  const auto &state = device.acquisition->state;
  if (state.route == device_role_name(role) && state.busy) return true;
  const auto &status = device.waveform(role).status;
  return status && status->active_id != 0;
}

std::optional<Error> feature_readiness_error(const DeviceObservation &device, const CollectionConfig &config) {
  if (!config.enable_feature_capture)
    return Error{"feature_capture_disabled", "配置尚未启用特征单次采集"};
  if (!device.mapping || device.mapping->feature_path.empty())
    return Error{"device_missing", "尚未发现特征 IIO 设备"};
  return feature_capture_precondition(device);
}

std::optional<Error> waveform_readiness_error(const DeviceObservation &device, DeviceRole role,
    const SensorConfig &sensor, const CollectionConfig &config, bool in_progress, bool stream_owned) {
  if (!model_supports_role(sensor.model, role))
    return Error{"model_not_supported", "当前型号不支持该波形采集"};
  if (!config.capture_enabled(role))
    return Error{std::string(device_role_name(role)) + "_capture_disabled", "配置尚未启用该路线采集"};
  if (device.waveform(role).cleanup_required) return Error{"cleanup_required", "该路线 Buffer 清理未确认"};
  if (!device.mapping || role_path(*device.mapping, role).empty())
    return Error{"device_missing", "尚未发现该路线 IIO 设备"};
  return waveform_capture_precondition(device, role, in_progress, stream_owned);
}

std::optional<Error> configuration_readiness_error(const DeviceObservation &device,
    const SensorConfig &sensor, const CollectionConfig &config,
    const std::optional<ValidatedOperation> &plan, std::array<bool, 2> stream_owned) {
  if (!config.enable_configuration)
    return Error{"configuration_disabled", "配置尚未启用驱动参数修改"};
  if (!plan) {
    if (!device.mapping || device.mapping->feature_path.empty())
      return Error{"device_missing", "尚未发现特征控制设备"};
    if (!device.acquisition) {
      const auto status = device.properties.find("feature/sensor_acquisition_status");
      if (status != device.properties.end() && status->second.error &&
          status->second.error->code == "invalid_acquisition_status")
        return status->second.error;
      return Error{"acquisition_status_unavailable", "驱动调度状态不可用"};
    }
    if (device.acquisition->state.idle_reason == "firmware_blocked")
      return Error{"device_busy", "驱动处于固件升级阻塞状态"};
    return std::nullopt;
  }
  ConfigurationPlan cfg_plan{plan->route, plan->settings, plan->uses_serial,
                             plan->pauses_waveform_stream, plan->touched_roles};
  return configuration_precondition(device, sensor, cfg_plan, stream_owned);
}

FeatureCaptureOutcome capture_feature(const DeviceMapping &mapping, const SensorConfig &sensor,
    int stale_after_ms, const DeviceOperation &task, const std::atomic<bool> &stopping,
    const std::string &expected_identity, const CaptureDeadlineObserver &on_deadline) {
  auto io = make_native_iio_io(DeviceRole::feature);
  return capture_feature(*io, mapping, sensor, stale_after_ms, task, stopping, expected_identity, on_deadline);
}

WaveformCaptureOutcome capture_waveform(const DeviceMapping &mapping, const DeviceOperation &task,
    const std::atomic<bool> &stopping, const std::string &expected_identity,
    const CaptureDeadlineObserver &on_deadline) {
  auto io = make_native_iio_io(task.report.route);
  return capture_waveform(*io, mapping, task, stopping, expected_identity, on_deadline);
}

ConfigurationResult execute_configuration(const DeviceMapping &mapping, const SensorConfig &sensor,
    const ValidatedOperation &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity, const CaptureDeadlineObserver &on_deadline) {
  auto io = make_native_iio_io(plan.route, plan.touched_roles);
  ConfigurationPlan cfg_plan{plan.route, plan.settings, plan.uses_serial,
                             plan.pauses_waveform_stream, plan.touched_roles};
  const auto outcome = apply_configuration(*io, mapping, sensor, cfg_plan, stopping, expected_identity, on_deadline);
  return {outcome.report, outcome.modified_serial_settings};
}

struct WaveformStreamController::Impl {
  WaveformStreamBridge bridge;
};

WaveformStreamController::WaveformStreamController() : impl_(std::make_unique<Impl>()) {}
WaveformStreamController::~WaveformStreamController() = default;

OperationReport WaveformStreamController::run(const DeviceMapping &mapping, DeviceRole role,
    const std::string &revision, const std::string &device_generation, const std::string &batch_prefix,
    const std::string &expected_identity, const std::atomic<bool> &stopping,
    const std::function<bool()> &keep_running,
    const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_automatic_batch,
    const std::function<void(bool, const std::optional<Error> &)> &on_state_change) {
  auto io = make_native_iio_io(role);
  return impl_->bridge.run(*io, mapping, role, revision, device_generation, batch_prefix,
                           expected_identity, stopping, keep_running, on_automatic_batch, on_state_change);
}

bool WaveformStreamController::is_streaming() const {
  return impl_->bridge.is_streaming();
}

std::optional<Error> WaveformStreamController::wait_until_streaming(
    std::chrono::steady_clock::time_point deadline, const std::atomic<bool> &stopping) {
  return impl_->bridge.wait_until_streaming(deadline, stopping);
}

WaveformCaptureOutcome WaveformStreamController::capture_manual(const DeviceOperation &task,
    const std::atomic<bool> &stopping, const CaptureDeadlineObserver &on_deadline) {
  ManualWaveformTicket ticket{task.id, task.request.requested_value, task.request.expected_revision,
                              task.request.expected_device_generation, on_deadline, std::nullopt};
  return impl_->bridge.capture_manual(ticket, stopping);
}

} // namespace edgesense
