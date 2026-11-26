#include "sensor/settings/settings.hpp"
#include "sensor/catalog/catalog.hpp"
#include "sensor/iio/iio.hpp"

#include <algorithm>
#include <sstream>
#include <thread>
#include <vector>

namespace edgesense {

namespace {

enum class SettingKind {
  acquisition_mode,
  alternating_enable,
  window_duration,
  raw_batch_samples,
  poll_mode,
  poll_fixed_interval,
  poll_min_interval,
  poll_max_interval,
  baudrate,
  sampling_rate_index,
  sampling_length_index,
  feature_enable,
  timestamp_clock
};

struct SettingDescriptor {
  const char *key;
  DeviceRole role;
  const char *relative_path;
  SettingKind kind;
  bool uses_serial;
  bool xyzs_only;
};

const std::vector<SettingDescriptor> &setting_descriptors() {
  static const std::vector<SettingDescriptor> descriptors{
      {"feature/sensor_acquisition_mode", DeviceRole::feature, "sensor_acquisition_mode",
       SettingKind::acquisition_mode, false, false},
      {"feature/sensor_alternating_feature_en", DeviceRole::feature, "sensor_alternating_feature_en",
       SettingKind::alternating_enable, false, false},
      {"feature/sensor_alternating_raw_en", DeviceRole::feature, "sensor_alternating_raw_en",
       SettingKind::alternating_enable, false, false},
      {"feature/sensor_alternating_sound_en", DeviceRole::feature, "sensor_alternating_sound_en",
       SettingKind::alternating_enable, false, true},
      {"feature/sensor_feature_duration_ms", DeviceRole::feature, "sensor_feature_duration_ms",
       SettingKind::window_duration, false, false},
      {"feature/sensor_raw_duration_ms", DeviceRole::feature, "sensor_raw_duration_ms",
       SettingKind::window_duration, false, false},
      {"feature/sensor_sound_duration_ms", DeviceRole::feature, "sensor_sound_duration_ms",
       SettingKind::window_duration, false, true},
      {"feature/sensor_raw_batch_samples", DeviceRole::feature, "sensor_raw_batch_samples",
       SettingKind::raw_batch_samples, false, false},
      {"feature/sensor_poll_mode", DeviceRole::feature, "sensor_poll_mode",
       SettingKind::poll_mode, false, false},
      {"feature/sensor_poll_fixed_interval_ms", DeviceRole::feature, "sensor_poll_fixed_interval_ms",
       SettingKind::poll_fixed_interval, false, false},
      {"feature/sensor_poll_min_interval_ms", DeviceRole::feature, "sensor_poll_min_interval_ms",
       SettingKind::poll_min_interval, false, false},
      {"feature/sensor_poll_max_interval_ms", DeviceRole::feature, "sensor_poll_max_interval_ms",
       SettingKind::poll_max_interval, false, false},
      {"feature/sensor_baudrate", DeviceRole::feature, "sensor_baudrate",
       SettingKind::baudrate, true, false},
      {"feature/sensor_sampling_rate_index", DeviceRole::feature, "sensor_sampling_rate_index",
       SettingKind::sampling_rate_index, true, false},
      {"feature/sensor_sampling_length_index", DeviceRole::feature, "sensor_sampling_length_index",
       SettingKind::sampling_length_index, true, false},
      {"feature/sensor_feature_enable", DeviceRole::feature, "sensor_feature_enable",
       SettingKind::feature_enable, true, true},
      {"feature/current_timestamp_clock", DeviceRole::feature, "current_timestamp_clock",
       SettingKind::timestamp_clock, false, false},
      {"raw/current_timestamp_clock", DeviceRole::raw, "current_timestamp_clock",
       SettingKind::timestamp_clock, false, false},
      {"sound/current_timestamp_clock", DeviceRole::sound, "current_timestamp_clock",
       SettingKind::timestamp_clock, false, true},
  };
  return descriptors;
}

const SettingDescriptor *find_setting(const std::string &key) {
  const auto &list = setting_descriptors();
  const auto it = std::find_if(list.begin(), list.end(), [&](const SettingDescriptor &desc) {
    return key == desc.key;
  });
  return it == list.end() ? nullptr : &(*it);
}

std::optional<Error> validate_single_value(const SettingDescriptor &desc, const std::string &value) {
  if (value.empty() || value.size() > 64)
    return Error{"invalid_request", std::string("配置值长度无效：") + desc.key};

  switch (desc.kind) {
  case SettingKind::acquisition_mode: {
    const auto &modes = acquisition_modes();
    if (std::find(modes.begin(), modes.end(), value) == modes.end())
      return Error{"invalid_request", "采集模式仅支持 feature、raw、sound、alternating 或 off"};
    return std::nullopt;
  }
  case SettingKind::alternating_enable:
    if (value != "0" && value != "1")
      return Error{"invalid_request", std::string(desc.key) + " 仅支持 0 或 1"};
    return std::nullopt;
  case SettingKind::window_duration: {
    const auto parsed = parse_integer(value);
    if (!parsed || *parsed.data < min_window_duration_ms || *parsed.data > max_window_duration_ms)
      return Error{"invalid_request", "采集窗口时长须为 100 至 60000 之间的整数毫秒"};
    return std::nullopt;
  }
  case SettingKind::raw_batch_samples: {
    const auto parsed = parse_integer(value);
    if (!parsed || !raw_sample_count_valid(*parsed.data))
      return Error{"invalid_request", "振动批次点数须为 1024 至 32768 之间的二次幂"};
    return std::nullopt;
  }
  case SettingKind::poll_mode: {
    const auto &modes = poll_modes();
    if (std::find(modes.begin(), modes.end(), value) == modes.end())
      return Error{"invalid_request", "特征轮询模式仅支持 fixed 或 adaptive"};
    return std::nullopt;
  }
  case SettingKind::poll_fixed_interval:
  case SettingKind::poll_min_interval:
  case SettingKind::poll_max_interval: {
    const auto parsed = parse_integer(value);
    if (!parsed || *parsed.data < min_poll_interval_ms || *parsed.data > max_poll_interval_ms)
      return Error{"invalid_request", "特征轮询周期须为 100 至 60000 之间的整数毫秒"};
    return std::nullopt;
  }
  case SettingKind::baudrate: {
    const auto parsed = parse_integer(value);
    const auto &bauds = supported_baudrates();
    if (!parsed || *parsed.data <= 0 ||
        std::find(bauds.begin(), bauds.end(), static_cast<std::uint32_t>(*parsed.data)) == bauds.end())
      return Error{"invalid_request", "不支持所请求的串口波特率"};
    return std::nullopt;
  }
  case SettingKind::sampling_rate_index: {
    const auto parsed = parse_integer(value);
    if (!parsed || *parsed.data < 0 ||
        static_cast<std::size_t>(*parsed.data) >= sampling_frequencies_hz().size())
      return Error{"invalid_request", "传感器采样率索引须在 0 至 9 之间"};
    return std::nullopt;
  }
  case SettingKind::sampling_length_index: {
    const auto parsed = parse_integer(value);
    if (!parsed || *parsed.data < 0 ||
        static_cast<std::size_t>(*parsed.data) >= sampling_lengths_samples().size())
      return Error{"invalid_request", "特征采样长度索引须在 0 至 5 之间"};
    return std::nullopt;
  }
  case SettingKind::feature_enable: {
    const auto parsed = parse_integer(value);
    if (!parsed || *parsed.data < 0 || *parsed.data > max_feature_enable_mask)
      return Error{"invalid_request", "高低频特征使能掩码须在 0 至 63 之间"};
    return std::nullopt;
  }
  case SettingKind::timestamp_clock: {
    const auto &clocks = supported_timestamp_clocks();
    if (std::find(clocks.begin(), clocks.end(), value) == clocks.end())
      return Error{"invalid_request", "IIO 时间戳时钟仅支持 realtime、monotonic、monotonic_raw、boottime 或 tai"};
    return std::nullopt;
  }
  }
  return Error{"invalid_request", "未知配置项"};
}

bool token_in_space_list(const std::string &list_text, const std::string &target) {
  std::istringstream stream(list_text);
  for (std::string token; stream >> token;) {
    if (token == target) return true;
  }
  return false;
}

std::optional<Error> verify_option_if_present(IioDeviceIo &io, const std::filesystem::path &available_path,
    const std::string &value, const char *error_code, const char *error_message) {
  const auto available = io.read_text(available_path);
  if (!available) {
    if (available.error && available.error->system_errno == ENOENT) return std::nullopt;
    return available.error;
  }
  if (!token_in_space_list(*available.data, value))
    return Error{error_code, error_message};
  return std::nullopt;
}

} // namespace

SettingKeyClassification classify_setting_key(const std::string &key, DeviceRole *out_role) {
  if (key == "feature/sensor_firmware_update") return SettingKeyClassification::firmware_update;
  if (const auto *desc = find_setting(key)) {
    if (out_role) *out_role = desc->role;
    return SettingKeyClassification::configurable;
  }
  return SettingKeyClassification::unknown;
}

Result<ConfigurationPlan> validate_configuration_settings(const std::map<std::string, std::string> &settings) {
  if (settings.empty() || settings.size() > 32)
    return failure<ConfigurationPlan>("invalid_request", "配置请求须包含 1 至 32 项有效设置");

  ConfigurationPlan plan;
  plan.settings = settings;
  bool role_assigned = false;

  for (const auto &[key, value] : settings) {
    if (key == "feature/sensor_firmware_update")
      return failure<ConfigurationPlan>("firmware_update_disabled", "OTA 固件升级尚未开放");
    const auto *desc = find_setting(key);
    if (!desc)
      return failure<ConfigurationPlan>("operation_not_implemented", "不支持修改此属性：" + key);
    if (const auto error = validate_single_value(*desc, value))
      return failure<ConfigurationPlan>(*error);

    if (!role_assigned) {
      plan.primary_role = desc->role;
      role_assigned = true;
    } else if (plan.primary_role != desc->role) {
      plan.primary_role = DeviceRole::feature;
    }
    if (desc->role == DeviceRole::raw) plan.touched_roles[1] = true;
    if (desc->role == DeviceRole::sound) plan.touched_roles[2] = true;
    if (desc->uses_serial) plan.uses_serial = true;
    if (desc->kind == SettingKind::timestamp_clock) {
      if (desc->role == DeviceRole::raw) plan.pauses_waveform_stream[0] = true;
      if (desc->role == DeviceRole::sound) plan.pauses_waveform_stream[1] = true;
    }
  }

  const auto min_it = settings.find("feature/sensor_poll_min_interval_ms");
  const auto max_it = settings.find("feature/sensor_poll_max_interval_ms");
  if (min_it != settings.end() && max_it != settings.end()) {
    const auto min_val = *parse_integer(min_it->second).data;
    const auto max_val = *parse_integer(max_it->second).data;
    if (min_val > max_val)
      return failure<ConfigurationPlan>("invalid_request", "自适应轮询下限不能大于上限");
  }

  const std::array<const char *, 3> alt_keys{
      "feature/sensor_alternating_feature_en",
      "feature/sensor_alternating_raw_en",
      "feature/sensor_alternating_sound_en"};
  bool all_present = true;
  bool any_enabled = false;
  for (const char *key : alt_keys) {
    const auto it = settings.find(key);
    if (it == settings.end()) all_present = false;
    else if (it->second == "1") any_enabled = true;
  }
  if (all_present && !any_enabled)
    return failure<ConfigurationPlan>("invalid_request", "交替模式至少须保留一条启用路线");

  return {std::move(plan), std::nullopt};
}

std::optional<Error> configuration_precondition(const DeviceObservation &device,
    const SensorConfig &sensor, const ConfigurationPlan &plan,
    std::array<bool, 2> stream_owned) {
  for (const auto &[key, value] : plan.settings) {
    const auto *desc = find_setting(key);
    if (!desc) return Error{"operation_not_implemented", "不支持修改此属性：" + key};
    if ((desc->xyzs_only && sensor.model != "xyzs") || !model_supports_role(sensor.model, desc->role))
      return Error{"model_not_supported", "当前传感器型号不支持此配置项：" + key};
    if (desc->kind == SettingKind::acquisition_mode && !model_supports_mode(sensor.model, value))
      return Error{"model_not_supported", "当前传感器型号不支持所请求的采集模式"};
    if (desc->kind == SettingKind::raw_batch_samples) {
      const auto parsed = parse_integer(value);
      if (!parsed || !raw_sample_count_valid(*parsed.data))
        return Error{"invalid_request", "振动批次点数须为 1024 至 32768 之间的二次幂"};
      const auto requested = static_cast<std::size_t>(*parsed.data);
      if (requested > model_max_raw_samples(sensor.model))
        return Error{"unsupported_raw_parameters", "当前传感器型号不支持所请求的振动批次点数"};
    }
  }

  if (!device.mapping || device.mapping->feature_path.empty())
    return Error{"device_missing", "尚未发现特征控制设备"};

  const auto text = [&](const std::string &key) -> std::optional<std::string> {
    const auto it = device.properties.find(key);
    if (it == device.properties.end() || it->second.error) return std::nullopt;
    return it->second.text;
  };

  for (const auto &[key, _] : plan.settings) {
    const auto *desc = find_setting(key);
    if (role_path(*device.mapping, desc->role).empty())
      return Error{"device_missing", "尚未发现目标角色的 IIO 设备"};
    if (desc->kind == SettingKind::timestamp_clock) {
      if (desc->role != DeviceRole::feature && device.waveform(desc->role).cleanup_required)
        return Error{"cleanup_required", "该路线 Buffer 清理未确认"};
      const bool owned = (desc->role == DeviceRole::raw && stream_owned[0]) ||
                         (desc->role == DeviceRole::sound && stream_owned[1]);
      if (!owned) {
        const auto enabled = text(attribute_key(desc->role, "buffer/enable"));
        if (!enabled) return Error{"buffer_state_unknown", "无法确认目标端点 Buffer 状态"};
        if (*enabled != "0") return Error{"external_buffer_active", "目标端点 Buffer 已有活跃消费者"};
      }
    }
  }

  if (!device.acquisition) {
    const auto status = device.properties.find("feature/sensor_acquisition_status");
    if (status != device.properties.end() && status->second.error &&
        status->second.error->code == "invalid_acquisition_status")
      return status->second.error;
    return Error{"acquisition_status_unavailable", "驱动调度状态不可用"};
  }

  const auto &state = device.acquisition->state;
  if (state.idle_reason == "firmware_blocked")
    return Error{"device_busy", "驱动处于固件升级阻塞状态"};

  if (plan.uses_serial) {
    if (!device.online) return Error{"offline", "设备尚未上线，无法修改传感器串口参数"};
    if (state.connection != "ready") return Error{"device_not_ready", "驱动尚未完成连接和配置"};
    if (state.idle_reason == "control_busy" || state.manual_active || state.manual_pending)
      return Error{"device_busy", "驱动正在执行独占控制或手动采集事务"};
  }

  // 在单改交替开关时预先检查是否会关掉最后一条启用路线。
  const bool touches_alt = plan.settings.count("feature/sensor_alternating_feature_en") ||
                           plan.settings.count("feature/sensor_alternating_raw_en") ||
                           plan.settings.count("feature/sensor_alternating_sound_en");
  if (touches_alt) {
    unsigned enabled_routes = 0;
    bool all_known = true;
    for (const auto &[role, attr] : std::array{
        std::pair{DeviceRole::feature, "feature/sensor_alternating_feature_en"},
        std::pair{DeviceRole::raw, "feature/sensor_alternating_raw_en"},
        std::pair{DeviceRole::sound, "feature/sensor_alternating_sound_en"}}) {
      if (!model_supports_role(sensor.model, role)) continue;
      const auto it = plan.settings.find(attr);
      const auto val = it != plan.settings.end() ? std::optional<std::string>(it->second) : text(attr);
      if (!val) all_known = false;
      else if (*val == "1") ++enabled_routes;
    }
    if (all_known && enabled_routes == 0)
      return Error{"invalid_alternating_routes", "交替模式至少须保留一条启用路线"};
  }

  return std::nullopt;
}

ConfigurationOutcome apply_configuration(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, const ConfigurationPlan &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity, const CaptureDeadlineObserver &on_deadline,
    std::optional<std::chrono::milliseconds> timeout_override) {
  ConfigurationOutcome outcome;
  outcome.modified_serial_settings = plan.uses_serial;

  run_operation(outcome.report, plan.primary_role, OperationKind::configuration,
      [&](OperationContext &operation) -> std::optional<Error> {
    if (stopping.load()) return Error{"service_stopping", "服务停止，配置尚未下发"};
    if (mapping.feature_path.empty()) return Error{"device_missing", "设备特征控制节点缺失"};
    const auto budget = timeout_override.value_or(
        plan.uses_serial ? std::chrono::milliseconds{60000} : std::chrono::milliseconds{15000});
    const auto deadline = std::chrono::steady_clock::now() + budget;
    if (on_deadline) on_deadline(deadline);

    IioOwnershipGuard guard(io);
    if (const auto error = io.acquire(mapping, expected_identity)) return error;
    const auto initial_identity = io.stream_identity(mapping);
    if (!initial_identity) return initial_identity.error;

    const auto before = decode_acquisition_snapshot(io.read_text(mapping.feature_path / "sensor_acquisition_status"));
    if (!before) return before.error;
    operation.before(*before.data);
    if (before.data->state.idle_reason == "firmware_blocked")
      return Error{"device_busy", "驱动处于固件升级阻塞状态"};

    if (plan.uses_serial) {
      const auto online = io.read_text(mapping.feature_path / "sensor_online");
      if (!online) return online.error;
      if (*online.data != "1") return Error{"offline", "设备尚未上线，无法修改传感器串口参数"};
      if (before.data->state.connection != "ready")
        return Error{"device_not_ready", "驱动尚未完成连接和配置"};
      if (before.data->state.idle_reason == "control_busy" ||
          before.data->state.manual_active || before.data->state.manual_pending)
        return Error{"device_busy", "驱动正在执行独占控制或手动采集事务"};
    }

    // 执行前统一复核型号、单值合法性、动态可选列表与跨项约束，避免写到一半因参数非法失败。
    for (const auto &[key, value] : plan.settings) {
      const auto *desc = find_setting(key);
      if (!desc) return Error{"operation_not_implemented", "不支持修改此属性：" + key};
      if (const auto val_err = validate_single_value(*desc, value)) return val_err;
      if ((desc->xyzs_only && sensor.model != "xyzs") || !model_supports_role(sensor.model, desc->role))
        return Error{"model_not_supported", "当前传感器型号不支持此配置项：" + key};
      if (desc->kind == SettingKind::raw_batch_samples) {
        const auto requested = static_cast<std::size_t>(*parse_integer(value).data);
        if (requested > model_max_raw_samples(sensor.model))
          return Error{"unsupported_raw_parameters", "当前传感器型号不支持所请求的振动批次点数"};
      }
    }
    if (const auto mode_it = plan.settings.find("feature/sensor_acquisition_mode"); mode_it != plan.settings.end()) {
      if (!model_supports_mode(sensor.model, mode_it->second))
        return Error{"model_not_supported", "当前传感器型号不支持所请求的采集模式"};
      if (const auto err = verify_option_if_present(io, mapping.feature_path / "sensor_acquisition_mode_available",
              mode_it->second, "unsupported_acquisition_mode", "驱动当前不支持所请求的采集模式"))
        return err;
    }
    if (const auto raw_it = plan.settings.find("feature/sensor_raw_batch_samples"); raw_it != plan.settings.end()) {
      if (const auto err = verify_option_if_present(io, mapping.feature_path / "sensor_raw_batch_samples_available",
              raw_it->second, "unsupported_raw_parameters", "设备不支持所请求的振动批次点数"))
        return err;
    }
    if (const auto baud_it = plan.settings.find("feature/sensor_baudrate"); baud_it != plan.settings.end()) {
      if (const auto err = verify_option_if_present(io, mapping.feature_path / "sensor_baudrate_available",
              baud_it->second, "unsupported_baudrate", "设备不支持所请求的串口波特率"))
        return err;
    }
    if (const auto rate_it = plan.settings.find("feature/sensor_sampling_rate_index"); rate_it != plan.settings.end()) {
      if (const auto err = verify_option_if_present(io, mapping.feature_path / "sensor_sampling_rate_index_available",
              rate_it->second, "unsupported_sampling_rate", "设备不支持所请求的采样率索引"))
        return err;
    }

    const bool touches_alt = plan.settings.count("feature/sensor_alternating_feature_en") ||
                             plan.settings.count("feature/sensor_alternating_raw_en") ||
                             plan.settings.count("feature/sensor_alternating_sound_en");
    if (touches_alt) {
      unsigned enabled_count = 0;
      for (const auto &[role, rel] : std::array{
          std::pair{DeviceRole::feature, "sensor_alternating_feature_en"},
          std::pair{DeviceRole::raw, "sensor_alternating_raw_en"},
          std::pair{DeviceRole::sound, "sensor_alternating_sound_en"}}) {
        if (!model_supports_role(sensor.model, role)) continue;
        const auto full_key = attribute_key(DeviceRole::feature, rel);
        const auto it = plan.settings.find(full_key);
        std::string effective;
        if (it != plan.settings.end()) {
          effective = it->second;
        } else {
          const auto current = io.read_text(mapping.feature_path / rel);
          if (!current) return current.error;
          effective = *current.data;
        }
        if (effective == "1") ++enabled_count;
      }
      if (enabled_count == 0)
        return Error{"invalid_alternating_routes", "交替模式至少须保留一条启用路线"};
    }

    std::optional<std::int64_t> current_poll_min, current_poll_max;
    const auto min_it = plan.settings.find("feature/sensor_poll_min_interval_ms");
    const auto max_it = plan.settings.find("feature/sensor_poll_max_interval_ms");
    if (min_it != plan.settings.end() || max_it != plan.settings.end()) {
      if (const auto text = io.read_text(mapping.feature_path / "sensor_poll_min_interval_ms")) {
        if (const auto parsed = parse_integer(*text.data)) current_poll_min = *parsed.data;
      } else if (text.error->system_errno != ENOENT) return text.error;
      if (const auto text = io.read_text(mapping.feature_path / "sensor_poll_max_interval_ms")) {
        if (const auto parsed = parse_integer(*text.data)) current_poll_max = *parsed.data;
      } else if (text.error->system_errno != ENOENT) return text.error;

      const auto effective_min = min_it != plan.settings.end() ?
          std::optional<std::int64_t>(*parse_integer(min_it->second).data) : current_poll_min;
      const auto effective_max = max_it != plan.settings.end() ?
          std::optional<std::int64_t>(*parse_integer(max_it->second).data) : current_poll_max;
      if (effective_min && effective_max && *effective_min > *effective_max)
        return Error{"invalid_poll_range", "自适应轮询下限不能大于当前上限"};
    }

    for (const auto role : device_roles) {
      const auto key = attribute_key(role, "current_timestamp_clock");
      if (!plan.settings.count(key)) continue;
      const auto &endpoint = role_path(mapping, role);
      if (endpoint.empty()) return Error{"device_missing", "目标时间戳时钟所属 IIO 设备缺失"};
      const auto enabled = io.read_text(endpoint / "buffer/enable");
      if (!enabled) return enabled.error;
      if (*enabled.data != "0")
        return Error{"external_buffer_active", "修改时间戳时钟前须停止对应 IIO Buffer"};
    }

    std::size_t applied_count = 0;
    const auto with_partial_context = [&](Error err) -> Error {
      if (applied_count > 0)
        err.message += "（此前已写入 " + std::to_string(applied_count) + " 项配置）";
      return err;
    };

    const auto check_budget = [&]() -> std::optional<Error> {
      if (stopping.load()) return with_partial_context({"service_stopping", "服务正在停止"});
      if (std::chrono::steady_clock::now() > deadline)
        return with_partial_context({"configuration_timeout", "驱动配置下发超时"});
      return std::nullopt;
    };

    const auto write_and_confirm = [&](DeviceRole role, const std::string &attribute,
                                       const std::string &expected) -> std::optional<Error> {
      const auto path = role_path(mapping, role) / attribute;
      if (const auto err = check_budget()) return err;
      if (const auto err = io.write_text(path, expected)) return with_partial_context(*err);
      const auto readback = io.read_text(path);
      if (!readback) return with_partial_context(*readback.error);
      outcome.report.readback[attribute_key(role, attribute)] = {*readback.data, utc_now()};
      if (*readback.data != expected)
        return with_partial_context(Error{"configuration_unconfirmed",
                     "属性读回未确认生效：" + path.filename().string()});
      ++applied_count;
      return std::nullopt;
    };

    operation.phase(OperationPhase::reading);

    // 1. 时间戳时钟
    for (const auto role : device_roles) {
      const auto key = attribute_key(role, "current_timestamp_clock");
      const auto it = plan.settings.find(key);
      if (it == plan.settings.end()) continue;
      if (const auto err = write_and_confirm(role, "current_timestamp_clock", it->second))
        return err;
    }

    // 2. 特征轮询区间与轮询模式（新下限高于旧上限时先升上限，反之先降下限）
    const bool raise_max_first = min_it != plan.settings.end() && current_poll_max &&
        *parse_integer(min_it->second).data > *current_poll_max;
    if (raise_max_first) {
      if (max_it != plan.settings.end())
        if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_poll_max_interval_ms", max_it->second))
          return err;
      if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_poll_min_interval_ms", min_it->second))
        return err;
    } else {
      if (min_it != plan.settings.end())
        if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_poll_min_interval_ms", min_it->second))
          return err;
      if (max_it != plan.settings.end())
        if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_poll_max_interval_ms", max_it->second))
          return err;
    }
    if (const auto it = plan.settings.find("feature/sensor_poll_fixed_interval_ms"); it != plan.settings.end()) {
      if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_poll_fixed_interval_ms", it->second))
        return err;
    }
    if (const auto it = plan.settings.find("feature/sensor_poll_mode"); it != plan.settings.end()) {
      if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_poll_mode", it->second))
        return err;
    }

    // 3. 交替路线开关（先开启 "1"，再关闭 "0"，避免触发驱动“禁止关闭最后一项”拒绝）
    for (const char *target_val : {"1", "0"}) {
      for (const char *rel : {"sensor_alternating_feature_en",
                              "sensor_alternating_raw_en",
                              "sensor_alternating_sound_en"}) {
        const auto it = plan.settings.find(attribute_key(DeviceRole::feature, rel));
        if (it == plan.settings.end() || it->second != target_val) continue;
        if (const auto err = write_and_confirm(DeviceRole::feature, rel, it->second))
          return err;
      }
    }

    // 4. 各路线窗口时长与默认振动批次点数
    for (const char *rel : {"sensor_feature_duration_ms", "sensor_raw_duration_ms",
                            "sensor_sound_duration_ms", "sensor_raw_batch_samples"}) {
      const auto it = plan.settings.find(attribute_key(DeviceRole::feature, rel));
      if (it == plan.settings.end()) continue;
      if (const auto err = write_and_confirm(DeviceRole::feature, rel, it->second))
        return err;
    }

    // 5. 自动采集模式（放在窗口与交替开关之后写入，使新窗口直接按完整目标配置启动）
    if (const auto it = plan.settings.find("feature/sensor_acquisition_mode"); it != plan.settings.end()) {
      if (const auto err = write_and_confirm(DeviceRole::feature, "sensor_acquisition_mode", it->second))
        return err;
    }

    // 6. 串口硬件参数（波特率变更会触发驱动保存重启与后台重连，等待重新上线后再写其余寄存器）
    if (const auto baud_it = plan.settings.find("feature/sensor_baudrate"); baud_it != plan.settings.end()) {
      if (const auto err = check_budget()) return err;
      if (const auto err = io.write_text(mapping.feature_path / "sensor_baudrate", baud_it->second))
        return with_partial_context(*err);
      const auto reconnect_deadline = std::min(deadline,
          std::chrono::steady_clock::now() + std::chrono::seconds{5});
      while (!stopping.load()) {
        const auto online = io.read_text(mapping.feature_path / "sensor_online");
        if (online && *online.data == "1") break;
        if (std::chrono::steady_clock::now() >= reconnect_deadline) break;
        std::this_thread::sleep_for(std::chrono::milliseconds{25});
      }
      const auto confirmed = io.read_text(mapping.feature_path / "sensor_baudrate");
      if (!confirmed) return with_partial_context(*confirmed.error);
      outcome.report.readback[baud_it->first] = {*confirmed.data, utc_now()};
      if (*confirmed.data != baud_it->second)
        return with_partial_context(Error{"configuration_unconfirmed", "串口波特率读回未确认生效"});
      ++applied_count;
    }

    for (const char *rel : {"sensor_sampling_rate_index",
                            "sensor_sampling_length_index",
                            "sensor_feature_enable"}) {
      const auto it = plan.settings.find(attribute_key(DeviceRole::feature, rel));
      if (it == plan.settings.end()) continue;
      if (const auto err = write_and_confirm(DeviceRole::feature, rel, it->second))
        return err;
    }

    operation.phase(OperationPhase::validating);
    const auto after_identity = io.stream_identity(mapping);
    if (!after_identity || *after_identity.data != *initial_identity.data)
      return Error{"device_changed", "配置下发期间设备身份发生变化"};
    const auto after = decode_acquisition_snapshot(io.read_text(mapping.feature_path / "sensor_acquisition_status"));
    if (!after) return after.error;
    operation.after(*after.data);
    return std::nullopt;
  });

  return outcome;
}

} // namespace edgesense
