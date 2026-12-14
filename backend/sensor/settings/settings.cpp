#include "sensor/settings/settings.hpp"
#include "sensor/catalog/catalog.hpp"
#include "sensor/iio/iio.hpp"

#include <algorithm>
#include <array>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace edgesense {

namespace {

// 同一类属性共用取值校验。写入顺序见 ordered_writes。
enum class SettingKind {
  acquisition_mode,      // 自动采集模式：feature / raw / sound / alternating / off。
  alternating_enable,    // 交替模式路线开关（feature/raw/sound 三项共用）：0 或 1。
  window_duration,       // 交替模式各路线窗口时长（三项共用）：100～60000 ms。
  raw_batch_samples,     // 默认振动批次采样点数：1024～32768 的二次幂。
  poll_mode,             // 特征轮询模式：fixed 或 adaptive。
  poll_interval,         // 固定周期和自适应上下限：100～60000 ms。
  baudrate,              // 传感器串口波特率（uses_serial）：17 档白名单。
  sampling_rate_index,   // 传感器采样率档位索引（uses_serial）：0～9。
  sampling_length_index, // 特征采样长度档位索引（uses_serial）：0～5。
  feature_enable,        // 高低频特征使能位掩码（uses_serial，仅 xyzs）：0～63。
  timestamp_clock        // IIO 端点时间戳时钟（三角色共用）：修改前须停对应 Buffer。
};

struct SettingDescriptor {
  const char *key;
  SettingKind kind;
  DeviceRole role;
  bool uses_serial = false;
  bool xyzs_only = false;
};

constexpr SettingDescriptor setting_descriptors[] = {
    {"feature/sensor_acquisition_mode", SettingKind::acquisition_mode, DeviceRole::feature},
    {"feature/sensor_alternating_feature_en", SettingKind::alternating_enable, DeviceRole::feature},
    {"feature/sensor_alternating_raw_en", SettingKind::alternating_enable, DeviceRole::feature},
    {"feature/sensor_alternating_sound_en", SettingKind::alternating_enable, DeviceRole::feature, false, true},
    {"feature/sensor_feature_duration_ms", SettingKind::window_duration, DeviceRole::feature},
    {"feature/sensor_raw_duration_ms", SettingKind::window_duration, DeviceRole::feature},
    {"feature/sensor_sound_duration_ms", SettingKind::window_duration, DeviceRole::feature, false, true},
    {"feature/sensor_raw_batch_samples", SettingKind::raw_batch_samples, DeviceRole::feature},
    {"feature/sensor_poll_mode", SettingKind::poll_mode, DeviceRole::feature},
    {"feature/sensor_poll_fixed_interval_ms", SettingKind::poll_interval, DeviceRole::feature},
    {"feature/sensor_poll_min_interval_ms", SettingKind::poll_interval, DeviceRole::feature},
    {"feature/sensor_poll_max_interval_ms", SettingKind::poll_interval, DeviceRole::feature},
    {"feature/sensor_baudrate", SettingKind::baudrate, DeviceRole::feature, true},
    {"feature/sensor_sampling_rate_index", SettingKind::sampling_rate_index, DeviceRole::feature, true},
    {"feature/sensor_sampling_length_index", SettingKind::sampling_length_index, DeviceRole::feature, true},
    {"feature/sensor_feature_enable", SettingKind::feature_enable, DeviceRole::feature, true, true},
    {"feature/current_timestamp_clock", SettingKind::timestamp_clock, DeviceRole::feature},
    {"raw/current_timestamp_clock", SettingKind::timestamp_clock, DeviceRole::raw},
    {"sound/current_timestamp_clock", SettingKind::timestamp_clock, DeviceRole::sound, false, true},
};

const SettingDescriptor *find_setting(const std::string &key) {
  for (const auto &desc : setting_descriptors)
    if (key == desc.key) return &desc;
  return nullptr;
}

// 三条路线的开关都位于 feature 端点，按此顺序检查和写入。
constexpr std::array alternating_switches{
    std::pair{DeviceRole::feature, "sensor_alternating_feature_en"},
    std::pair{DeviceRole::raw, "sensor_alternating_raw_en"},
    std::pair{DeviceRole::sound, "sensor_alternating_sound_en"}};

bool touches_alternating(const ValidatedOperation &plan) {
  for (const auto &[role, path] : alternating_switches)
    if (plan.settings.count(attribute_key(DeviceRole::feature, path))) return true;
  return false;
}

std::optional<Error> serial_precondition(bool online, const AcquisitionState &state) {
  if (!online) return Error{"offline", "设备尚未上线，无法修改传感器串口参数"};
  if (state.connection != "ready") return Error{"device_not_ready", "驱动尚未完成连接和配置"};
  if (state.idle_reason == "control_busy" || state.manual_active || state.manual_pending)
    return Error{"device_busy", "驱动正在执行独占控制或手动采集事务"};
  return std::nullopt;
}

std::optional<Error> validate_single_value(const SettingDescriptor &desc, const std::string &value) {
  if (value.empty() || value.size() > 64)
    return Error{"invalid_request", std::string("配置值长度无效：") + desc.key};

  const auto one_of = [&](const auto &options, const char *message) -> std::optional<Error> {
    if (std::find(options.begin(), options.end(), value) == options.end())
      return Error{"invalid_request", message};
    return std::nullopt;
  };
  const auto in_range = [&](std::int64_t min, std::int64_t max, const char *message) -> std::optional<Error> {
    const auto n = parse_integer(value);
    if (!n || *n.data < min || *n.data > max) return Error{"invalid_request", message};
    return std::nullopt;
  };

  switch (desc.kind) {
  case SettingKind::acquisition_mode:
    return one_of(acquisition_modes(), "采集模式仅支持 feature、raw、sound、alternating 或 off");
  case SettingKind::poll_mode:
    return one_of(poll_modes(), "特征轮询模式仅支持 fixed 或 adaptive");
  case SettingKind::timestamp_clock:
    return one_of(supported_timestamp_clocks(), "IIO 时间戳时钟仅支持 realtime、monotonic、monotonic_raw、boottime 或 tai");
  case SettingKind::alternating_enable:
    if (value != "0" && value != "1") return Error{"invalid_request", std::string(desc.key) + " 仅支持 0 或 1"};
    return std::nullopt;
  case SettingKind::window_duration:
    return in_range(min_window_duration_ms, max_window_duration_ms, "采集窗口时长须为 100 至 60000 之间的整数毫秒");
  case SettingKind::poll_interval:
    return in_range(min_poll_interval_ms, max_poll_interval_ms, "特征轮询周期须为 100 至 60000 之间的整数毫秒");
  case SettingKind::sampling_rate_index:
    return in_range(0, sampling_frequencies_hz().size() - 1, "传感器采样率索引须在 0 至 9 之间");
  case SettingKind::sampling_length_index:
    return in_range(0, sampling_lengths_samples().size() - 1, "特征采样长度索引须在 0 至 5 之间");
  case SettingKind::feature_enable:
    return in_range(0, max_feature_enable_mask, "高低频特征使能掩码须在 0 至 63 之间");
  case SettingKind::raw_batch_samples: {
    const auto n = parse_integer(value);
    if (!n || !raw_sample_count_valid(*n.data))
      return Error{"invalid_request", "振动批次点数须为 1024 至 32768 之间的二次幂"};
    return std::nullopt;
  }
  case SettingKind::baudrate: {
    const auto n = parse_integer(value);
    const auto &bauds = supported_baudrates();
    // 保持输入为 int64_t，避免窄化后误中白名单。
    if (!n || std::find(bauds.begin(), bauds.end(), *n.data) == bauds.end())
      return Error{"invalid_request", "不支持所请求的串口波特率"};
    return std::nullopt;
  }
  }
  return Error{"invalid_request", "未知配置项"};
}

std::optional<Error> validate_model(const SensorConfig &sensor, const ValidatedOperation &plan) {
  for (const auto &[key, value] : plan.settings) {
    const auto *desc = find_setting(key);
    if (!desc) return Error{"operation_not_implemented", "不支持修改此属性：" + key};
    if (const auto error = validate_single_value(*desc, value)) return error;
    if ((desc->xyzs_only && sensor.model != "xyzs") || !model_supports_role(sensor.model, desc->role))
      return Error{"model_not_supported", "当前传感器型号不支持此配置项：" + key};
    if (desc->kind == SettingKind::acquisition_mode && !model_supports_mode(sensor.model, value))
      return Error{"model_not_supported", "当前传感器型号不支持所请求的采集模式"};
    if (desc->kind == SettingKind::raw_batch_samples &&
        static_cast<std::size_t>(*parse_integer(value).data) > model_max_raw_samples(sensor.model))
      return Error{"unsupported_raw_parameters", "当前传感器型号不支持所请求的振动批次点数"};
  }
  return std::nullopt;
}

// 提交时可用缓存中的路线状态，缺少的值留到执行前从驱动读回。
template <typename ReadSwitch>
std::optional<Error> check_routes(const SensorConfig &sensor, const ValidatedOperation &plan, ReadSwitch read) {
  if (!touches_alternating(plan)) return std::nullopt;
  bool enabled = false;
  for (const auto &[role, path] : alternating_switches) {
    if (!model_supports_role(sensor.model, role)) continue;
    const auto it = plan.settings.find(attribute_key(DeviceRole::feature, path));
    if (it != plan.settings.end()) {
      if (it->second == "1") enabled = true;
    } else {
      const auto current = read(path);
      if (current.error) return current.error;
      if (!current.data) return std::nullopt; // 缓存不全时留到执行前复核。
      if (*current.data == "1") enabled = true;
    }
  }
  if (!enabled) return Error{"invalid_alternating_routes", "交替模式至少须保留一条启用路线"};
  return std::nullopt;
}

// list_text 为驱动 *_available 节点空格分隔的可选值列表，例 "raw feature sound alternating off"；target 例 "alternating"。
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

std::optional<Error> configuration_key_error(const std::string &key) {
  if (key == "feature/sensor_firmware_update")
    return Error{"firmware_update_disabled", "OTA 固件升级尚未开放"};
  if (!find_setting(key))
    return Error{"operation_not_implemented", "不支持所请求的设备操作"};
  return std::nullopt;
}

// settings 键为完整属性键（例 "feature/sensor_acquisition_mode"、"raw/current_timestamp_clock"），值为待写文本（例 "alternating"、"monotonic"）。
Result<ValidatedOperation> validate_configuration_settings(const std::map<std::string, std::string> &settings) {
  if (settings.empty() || settings.size() > 32)
    return failure<ValidatedOperation>("invalid_request", "配置请求须包含 1 至 32 项有效设置");

  ValidatedOperation plan;
  plan.settings = settings;
  bool role_assigned = false;
  std::size_t disabled_routes = 0;

  for (const auto &[key, value] : settings) {
    if (key == "feature/sensor_firmware_update")
      return failure<ValidatedOperation>("firmware_update_disabled", "OTA 固件升级尚未开放");
    const auto *desc = find_setting(key);
    if (!desc)
      return failure<ValidatedOperation>("operation_not_implemented", "不支持修改此属性：" + key);
    if (const auto error = validate_single_value(*desc, value))
      return failure<ValidatedOperation>(*error);

    if (!role_assigned) {
      plan.route = desc->role;
      role_assigned = true;
    } else if (plan.route != desc->role) {
      plan.route = DeviceRole::feature;
    }
    plan.touched_roles[role_ordinal(desc->role)] = true;
    if (desc->kind == SettingKind::alternating_enable && value == "0") ++disabled_routes;
    if (desc->uses_serial) plan.uses_serial = true;
    if (desc->kind == SettingKind::timestamp_clock) {
      if (const auto idx = waveform_role_ordinal(desc->role))
        plan.pauses_waveform_stream[*idx] = true;
    }
  }

  const auto min_it = settings.find("feature/sensor_poll_min_interval_ms");
  const auto max_it = settings.find("feature/sensor_poll_max_interval_ms");
  if (min_it != settings.end() && max_it != settings.end()) {
    const auto min_val = *parse_integer(min_it->second).data;
    const auto max_val = *parse_integer(max_it->second).data;
    if (min_val > max_val)
      return failure<ValidatedOperation>("invalid_request", "自适应轮询下限不能大于上限");
  }

  // 缺少开关时还须结合型号和当前状态判断。
  if (disabled_routes == alternating_switches.size())
    return failure<ValidatedOperation>("invalid_request", "交替模式至少须保留一条启用路线");

  return {std::move(plan), std::nullopt};
}

std::optional<Error> configuration_precondition(const DeviceObservation &device,
    const SensorConfig &sensor, const ValidatedOperation &plan,
    std::array<bool, waveform_roles.size()> stream_owned) {
  if (const auto error = validate_model(sensor, plan)) return error;

  if (!device.mapping || device.mapping->feature_path.empty())
    return Error{"device_missing", "尚未发现特征控制设备"};

  for (const auto &[key, _] : plan.settings) {
    const auto *desc = find_setting(key);
    if (role_path(*device.mapping, desc->role).empty())
      return Error{"device_missing", "尚未发现目标角色的 IIO 设备"};
    if (desc->kind == SettingKind::timestamp_clock) {
      if (desc->role != DeviceRole::feature && device.waveform(desc->role).cleanup_required)
        return Error{"cleanup_required", "该路线 Buffer 清理未确认"};
      const auto wf_idx = waveform_role_ordinal(desc->role);
      const bool owned = wf_idx && stream_owned[*wf_idx];
      if (!owned) {
        const auto enabled = attribute_text(device.properties, attribute_key(desc->role, "buffer/enable"));
        if (!enabled) return Error{"buffer_state_unknown", "无法确认目标端点 Buffer 状态"};
        if (*enabled != "0") return Error{"external_buffer_active", "目标端点 Buffer 已有活跃消费者"};
      }
    }
  }

  if (auto error = device.acquisition_error()) return error;

  const auto &state = device.acquisition->state;
  if (state.idle_reason == "firmware_blocked")
    return Error{"device_busy", "驱动处于固件升级阻塞状态"};

  if (plan.uses_serial) {
    if (auto error = serial_precondition(device.online, state)) return error;
  }

  return check_routes(sensor, plan, [&](const char *path) -> Result<std::string> {
    return {attribute_text(device.properties, attribute_key(DeviceRole::feature, path)), std::nullopt};
  });
}

namespace {
using WritePlan = std::vector<const SettingDescriptor *>;

// 所有静态规则与设备当前约束均通过后，再按驱动需要的顺序下发。
WritePlan ordered_writes(const ValidatedOperation &plan, bool raise_max_first) {
  WritePlan writes;
  writes.reserve(plan.settings.size());
  const auto add = [&](const char *key) {
    if (plan.settings.count(key)) writes.push_back(find_setting(key));
  };
  const auto group = [&](SettingKind kind, const char *value = nullptr) {
    for (const auto &desc : setting_descriptors) {
      if (desc.kind != kind) continue;
      const auto it = plan.settings.find(desc.key);
      if (it != plan.settings.end() && (!value || it->second == value)) writes.push_back(&desc);
    }
  };

  group(SettingKind::timestamp_clock);
  // 新下限高于旧上限时先升上限，反之先降下限。
  const char *first = "feature/sensor_poll_min_interval_ms";
  const char *second = "feature/sensor_poll_max_interval_ms";
  if (raise_max_first) std::swap(first, second);
  add(first);
  add(second);
  add("feature/sensor_poll_fixed_interval_ms");
  group(SettingKind::poll_mode);
  // 先开再关，避免中途无可用路线。最后切换模式，让新窗口直接生效。
  group(SettingKind::alternating_enable, "1");
  group(SettingKind::alternating_enable, "0");
  group(SettingKind::window_duration);
  group(SettingKind::raw_batch_samples);
  group(SettingKind::acquisition_mode);
  group(SettingKind::baudrate);
  group(SettingKind::sampling_rate_index);
  group(SettingKind::sampling_length_index);
  group(SettingKind::feature_enable);
  return writes;
}

std::optional<Error> prepare_writes(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, const ValidatedOperation &plan, WritePlan &writes) {
  if (const auto error = validate_model(sensor, plan)) return error;
  const auto available = [&](const char *name, const char *code, const char *message) -> std::optional<Error> {
    const auto it = plan.settings.find(attribute_key(DeviceRole::feature, name));
    if (it == plan.settings.end()) return std::nullopt;
    return verify_option_if_present(io, mapping.feature_path / (std::string(name) + "_available"),
                                    it->second, code, message);
  };
  if (auto e = available("sensor_acquisition_mode", "unsupported_acquisition_mode", "驱动当前不支持所请求的采集模式")) return e;
  if (auto e = available("sensor_raw_batch_samples", "unsupported_raw_parameters", "设备不支持所请求的振动点数")) return e;
  if (auto e = available("sensor_baudrate", "unsupported_baudrate", "设备不支持所请求的串口波特率")) return e;
  if (auto e = available("sensor_sampling_rate_index", "unsupported_sampling_rate", "设备不支持所请求的采样率索引")) return e;

  const auto read_switch = [&](const char *name) { return io.read_text(mapping.feature_path / name); };
  if (auto error = check_routes(sensor, plan, read_switch)) return error;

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
  const bool raise_max_first = min_it != plan.settings.end() && current_poll_max &&
      *parse_integer(min_it->second).data > *current_poll_max;
  writes = ordered_writes(plan, raise_max_first);
  if (writes.size() != plan.settings.size()) return Error{"invalid_request", "配置写入计划不完整"};
  return std::nullopt;
}

using Clock = std::chrono::steady_clock;

void wait_for_reconnect(IioDeviceIo &io, const DeviceMapping &mapping,
    Clock::time_point deadline, const std::atomic<bool> &stopping) {
  const auto limit = std::min(deadline, Clock::now() + std::chrono::seconds{5});
  while (!stopping.load()) {
    const auto online = io.read_text(mapping.feature_path / "sensor_online");
    if ((online && *online.data == "1") || Clock::now() >= limit) break;
    std::this_thread::sleep_for(std::chrono::milliseconds{25});
  }
}

std::optional<Error> execute_writes(IioDeviceIo &io, const DeviceMapping &mapping,
    const ValidatedOperation &plan, const WritePlan &writes, const std::atomic<bool> &stopping,
    Clock::time_point deadline, OperationReport &report) {
  const auto check_budget = [&]() -> std::optional<Error> {
    if (stopping.load()) return Error{"service_stopping", "服务正在停止"};
    if (Clock::now() > deadline) return Error{"configuration_timeout", "驱动配置下发超时"};
    return std::nullopt;
  };
  const auto pause = [&](std::chrono::milliseconds delay) {
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
    if (!stopping.load() && remaining.count() > 0) std::this_thread::sleep_for(std::min(delay, remaining));
  };

  bool wrote_serial = false;
  const auto write_one = [&](const SettingDescriptor *desc) -> std::optional<Error> {
    const auto &value = plan.settings.at(desc->key);
    const std::string key = desc->key;
    const auto path = role_path(mapping, desc->role) / key.substr(key.find('/') + 1);
    const bool reboot = desc->kind == SettingKind::baudrate;
    const auto retry = [&](const Error &error) {
      return desc->uses_serial && !reboot && error.system_errno == ETIMEDOUT &&
             !stopping.load() && Clock::now() < deadline;
    };

    if (desc->uses_serial && wrote_serial) pause(std::chrono::milliseconds{25});
    if (const auto error = check_budget()) return error;
    auto error = io.write_text(path, value);
    if (error && retry(*error)) {
      pause(std::chrono::milliseconds{30});
      if (const auto expired = check_budget()) return expired;
      error = io.write_text(path, value);
    }
    if (error) return error;
    if (reboot) wait_for_reconnect(io, mapping, deadline, stopping);

    // 读回与写入各自最多重试一次。读回超时不能重复写寄存器。
    auto actual = io.read_text(path);
    if (!actual && retry(*actual.error)) {
      pause(std::chrono::milliseconds{30});
      if (const auto expired = check_budget()) return expired;
      actual = io.read_text(path);
    }
    if (!actual) return actual.error;
    report.readback[key] = {*actual.data, utc_now()};
    if (*actual.data != value)
      return Error{"configuration_unconfirmed", reboot ? "串口波特率读回未确认生效" :
                   "属性读回未确认生效：" + path.filename().string()};
    return std::nullopt;
  };

  for (const auto *desc : writes) {
    // 写入无法原子回滚，保留失败项读回，仅报告此前已确认的项数。
    const auto applied = report.readback.size();
    if (auto error = write_one(desc)) {
      if (applied) error->message += "（此前已写入 " + std::to_string(applied) + " 项配置）";
      return error;
    }
    wrote_serial = wrote_serial || desc->uses_serial;
  }
  return std::nullopt;
}
} // namespace

ConfigurationOutcome apply_configuration(IioDeviceIo &io, const DeviceMapping &mapping,
    const SensorConfig &sensor, const ValidatedOperation &plan, const std::atomic<bool> &stopping,
    const std::string &expected_identity, const CaptureDeadlineObserver &on_deadline,
    std::optional<std::chrono::milliseconds> timeout_override) {
  ConfigurationOutcome outcome;
  outcome.modified_serial_settings = plan.uses_serial;

  run_operation(outcome.report, plan.route, OperationKind::configuration,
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
      if (auto error = serial_precondition(*online.data == "1", before.data->state)) return error;
    }

    WritePlan writes;
    if (auto error = prepare_writes(io, mapping, sensor, plan, writes)) return error;
    operation.phase(OperationPhase::reading);
    if (auto error = execute_writes(io, mapping, plan, writes, stopping, deadline, outcome.report)) return error;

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
