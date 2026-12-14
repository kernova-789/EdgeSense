#include "collector/collector.hpp"
#include "sensor/sensor.hpp"
#include "sensor/catalog/catalog.hpp"
#include "storage/storage.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace edgesense {
namespace {
constexpr std::size_t operation_limit = 1024;
constexpr auto control_refresh_interval = std::chrono::seconds{30};
constexpr auto stream_retry_backoff = std::chrono::milliseconds{300};

OperationReply rejected(OperationDisposition disposition, const std::string &code, const std::string &message) {
  return {std::nullopt, Error{code, message}, disposition};
}

bool valid_request_id(const std::string &id) {
  if (id.empty() || id.size() > 128) return false;
  for (unsigned char c : id) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ':') continue;
    return false;
  }
  return true;
}

void fail_operation(DeviceOperation &operation, Error error) {
  operation.state = "failed";
  operation.message = error.message;
  operation.report.error = std::move(error);
  finish_operation(operation.report);
}

std::size_t waveform_role_index(DeviceRole role) {
  return role == DeviceRole::raw ? 0u : 1u;
}

const char *queued_message(OperationKind kind) {
  switch (kind) {
  case OperationKind::feature_capture: return "特征单次采集已排队";
  case OperationKind::batch_capture: return "波形采集已排队";
  case OperationKind::configuration: return "驱动参数配置已排队";
  case OperationKind::observation: break;
  }
  return "设备操作已排队";
}

const char *running_message(OperationKind kind) {
  switch (kind) {
  case OperationKind::feature_capture: return "正在执行特征单次采集";
  case OperationKind::batch_capture: return "正在执行波形采集";
  case OperationKind::configuration: return "正在应用驱动参数配置";
  case OperationKind::observation: break;
  }
  return "正在执行设备操作";
}

const char *succeeded_message(OperationKind kind) {
  switch (kind) {
  case OperationKind::feature_capture: return "特征单次采集已完成";
  case OperationKind::batch_capture: return "波形采集已完成";
  case OperationKind::configuration: return "驱动参数配置已生效";
  case OperationKind::observation: break;
  }
  return "设备操作已完成";
}

const char *cleanup_waiting_message(OperationKind kind) {
  return kind == OperationKind::configuration ? "参数配置仍在等待收尾" : "采集任务仍在收尾";
}

} // namespace

struct Collector::Device {
  struct RunningOperation {
    OperationKind kind;
    DeviceRole route;
    std::string generation; // 本次任务绑定时的设备代次标识，例 "device-9a3f01c8-0-1"。
    std::optional<std::chrono::steady_clock::time_point> deadline;
  };

  struct QueuedEntry {
    std::string id; // 排队中的任务 ID，例 "raw-9a3f01c8-0-1" 或 "config-9a3f01c8-0-2"。
    ValidatedOperation plan;
  };

  struct RouteStreamSlot {
    DeviceRole role = DeviceRole::raw;
    WaveformStreamController controller;
    std::thread worker;
    bool enabled = false;
    bool active = false;
    bool starting = false;
    bool paused_for_config = false;
    std::optional<Error> stream_error;
    std::chrono::steady_clock::time_point retry_after{};
  };

  explicit Device(std::size_t index) : index(index) {
    observation.received_at = utc_now();
    observation.error = Error{"initializing", "等待首次设备发现和有效采样"};
    streams[0].role = DeviceRole::raw;
    streams[1].role = DeviceRole::sound;
  }

  bool waiting_for_cleanup() const {
    return running && running->deadline && std::chrono::steady_clock::now() >= *running->deadline;
  }

  void record_terminal(const std::string &id) {
    terminal_operations.push_back(id);
  }

  void evict_terminal_for_capacity() {
    while (operations.size() >= operation_limit && !terminal_operations.empty()) {
      const std::string oldest_id = std::move(terminal_operations.front());
      terminal_operations.pop_front();
      const auto it = operations.find(oldest_id);
      if (it == operations.end()) continue;
      request_ids.erase(it->second.request.client_request_id);
      operations.erase(it);
    }
  }

  const std::size_t index;
  SensorObserver observer;
  std::mutex observation_mutex; // 串行观察及快照发布，不参与波形收流。
  std::thread observer_worker;
  std::thread operation_worker;
  std::array<RouteStreamSlot, 2> streams;
  mutable std::mutex mutex;
  std::condition_variable observer_wake;
  std::condition_variable operation_wake;
  std::condition_variable stream_wake;
  std::condition_variable stream_state_cv;
  DeviceObservation observation;
  AttributeObservations control_attributes;
  std::optional<Error> control_attribute_error;
  bool control_stale = true;
  std::chrono::steady_clock::time_point next_control_refresh{};
  std::uint64_t generation = 0;
  std::uint64_t next_operation = 0;
  std::map<std::string, DeviceOperation> operations; // 键为后端任务 ID，例 "raw-9a3f01c8-0-1"；值为任务快照。
  std::map<std::string, std::string> request_ids;    // 幂等映射：键为 client_request_id（例 "capture-001"），值为后端任务 ID。
  std::deque<std::string> terminal_operations;       // 按完成顺序记录已终结的任务 ID，用于超容量时淘汰最旧记录。
  std::deque<QueuedEntry> pending;
  std::optional<RunningOperation> running;
};

struct Collector::PreparedExecution {
  std::optional<Error> error;
  DeviceMapping mapping;
  std::string identity; // 准备执行时锁定的 sysfs_identity 多行设备指纹。
};

struct Collector::OperationExecutionResult {
  OperationReport report;
  std::shared_ptr<const WaveformBatch> batch;
  std::optional<FeatureObservation> feature;
  bool refresh_serial_controls = false;
};

struct Collector::PendingStorageHandoff {
  std::shared_ptr<const WaveformBatch> waveform;
  std::optional<FeatureObservation> feature;
  std::string device_generation; // 入库时绑定的设备代次标识，例 "device-9a3f01c8-0-1"。
};

Collector::Collector(CollectionConfig config, WaveformExecutor waveform_executor)
    : Collector(std::move(config), Executors{std::move(waveform_executor), {}, {}, {}}) {}

Collector::Collector(CollectionConfig config, Executors executors)
    : config_(std::move(config)), executors_(std::move(executors)),
      run_id_(generate_run_id()) {
  for (std::size_t index = 0; index < config_.sensors.size(); ++index) {
    auto device = std::make_unique<Device>(index);
    const auto &model = config_.sensors[index].model;
    const bool allow_stream_worker = !executors_.waveform || static_cast<bool>(executors_.stream);
    for (std::size_t r = 0; r < waveform_roles.size(); ++r) {
      const auto role = waveform_roles[r];
      device->streams[r].enabled = allow_stream_worker &&
          config_.capture_enabled(role) && model_supports_role(model, role);
    }
    devices_.push_back(std::move(device));
  }
}

Collector::~Collector() { stop(); }

void Collector::start() {
  if (!stopping_.exchange(false)) return;
  try {
    for (auto &device : devices_) {
      device->observer_worker = std::thread([this, slot = device.get()] { observe_periodically(*slot); });
      device->operation_worker = std::thread([this, slot = device.get()] { run_operations(*slot); });
      for (std::size_t r = 0; r < device->streams.size(); ++r) {
        if (device->streams[r].enabled)
          device->streams[r].worker = std::thread([this, slot = device.get(), r] { run_waveform_stream(*slot, r); });
      }
    }
  } catch (...) {
    stop();
    throw;
  }
}

void Collector::stop() {
  stopping_ = true;
  for (auto &device : devices_) {
    {
      std::lock_guard<std::mutex> lock(device->mutex);
      for (const auto &queued : device->pending) {
        fail_operation(device->operations.at(queued.id), {"service_stopping", "服务停止，尚未执行操作"});
        device->record_terminal(queued.id);
      }
      device->pending.clear();
    }
    device->observer_wake.notify_one();
    device->operation_wake.notify_one();
    device->stream_wake.notify_all();
    device->stream_state_cv.notify_all();
  }
  for (auto &device : devices_) {
    if (device->operation_worker.joinable()) device->operation_worker.join();
    for (auto &stream : device->streams)
      if (stream.worker.joinable()) stream.worker.join();
    if (device->observer_worker.joinable()) device->observer_worker.join();
  }
}

void Collector::collect_once() {
  if (!stopping_) throw std::logic_error("采集已在运行");
  for (auto &device : devices_) {
    refresh(*device);
    refresh_control_attributes(*device, true);
  }
}

void Collector::observe_periodically(Device &device) {
  const auto interval = std::chrono::milliseconds(config_.poll_interval_ms);
  while (!stopping_) {
    refresh(device);
    std::unique_lock<std::mutex> lock(device.mutex);
    device.observer_wake.wait_for(lock, interval, [&] { return stopping_.load(); });
  }
}

void Collector::run_waveform_stream(Device &device, std::size_t role_index) {
  auto &slot = device.streams.at(role_index);
  const auto role = slot.role;
  while (!stopping_) {
    DeviceMapping mapping;
    std::string identity;
    std::string revision;
    std::string generation_token;
    std::uint64_t generation = 0;
    {
      std::unique_lock<std::mutex> lock(device.mutex);
      while (!stopping_) {
        const auto now = std::chrono::steady_clock::now();
        const bool selected = !slot.paused_for_config &&
            !device.observation.verified_device_identity.empty() &&
            device_selects_automatic_waveform(device.observation, role);
        if (selected && now >= slot.retry_after) break;
        if (selected && now < slot.retry_after)
          device.stream_wake.wait_until(lock, slot.retry_after);
        else
          device.stream_wake.wait(lock);
      }
      if (stopping_) return;
      mapping = *device.observation.mapping;
      identity = device.observation.verified_device_identity;
      generation = device.generation;
      generation_token = device.observation.device_generation;
      revision = config_.sensors.at(device.index).revision;
      slot.starting = true;
      slot.stream_error.reset();
      device.stream_state_cv.notify_all();
    }

    const std::string batch_prefix = std::string("auto-") + device_role_name(role) + "-" +
        run_id_ + "-" + std::to_string(device.index);

    const auto keep_running = [&]() {
      std::lock_guard<std::mutex> lock(device.mutex);
      if (stopping_.load() || slot.paused_for_config || device.generation != generation) return false;
      return device_retaining_waveform_stream(device.observation, role);
    };

    const auto on_automatic_batch = [&](std::shared_ptr<const WaveformBatch> batch) {
      bool accepted = false;
      {
        std::lock_guard<std::mutex> lock(device.mutex);
        if (device.generation == generation) {
          auto &wf = device.observation.waveform(role);
          wf.batch = batch;
          wf.batch_observed_at = std::chrono::steady_clock::now();
          accepted = true;
        }
      }
      if (accepted && storage_ && batch) {
        storage_->record_waveform(config_.sensors.at(device.index), role, std::move(batch));
      }
    };

    const auto on_state_change = [&](bool active, const std::optional<Error> &error) {
      std::lock_guard<std::mutex> lock(device.mutex);
      slot.starting = false;
      slot.active = active;
      if (active) slot.stream_error.reset();
      else if (error && device.generation == generation) slot.stream_error = error;
      device.stream_state_cv.notify_all();
    };

    OperationReport report;
    try {
      report = executors_.stream ?
          executors_.stream(device.index, role, revision, generation_token, batch_prefix,
                            stopping_, keep_running, on_automatic_batch, on_state_change) :
          slot.controller.run(mapping, role, revision, generation_token, batch_prefix,
                              identity, stopping_, keep_running, on_automatic_batch, on_state_change);
    } catch (const std::exception &error) {
      report.error = Error{"stream_failed", error.what()};
      report.cleanup_required = true;
      log_error("collector", "自动波形流异常（" + config_.sensors.at(device.index).id + "/" +
                                 device_role_name(role) + "）：" + error.what());
    } catch (...) {
      report.error = Error{"stream_failed", "连续波形流执行器异常"};
      report.cleanup_required = true;
      log_error("collector", "自动波形流未知异常：" + config_.sensors.at(device.index).id);
    }

    bool log_stream_err = false;
    {
      std::lock_guard<std::mutex> lock(device.mutex);
      slot.starting = false;
      slot.active = false;
      if (device.generation == generation) {
        if (report.cleanup_required)
          device.observation.waveform(role).cleanup_required = true;
        if (report.error && !stopping_.load() && !slot.paused_for_config) {
          slot.stream_error = report.error;
          slot.retry_after = std::chrono::steady_clock::now() + stream_retry_backoff;
          log_stream_err = true;
        } else {
          slot.stream_error.reset();
          slot.retry_after = {};
        }
      }
      device.stream_state_cv.notify_all();
    }
    if (log_stream_err && report.error) {
      log_warn("collector", "连续波形流退出并将退避重试（" + config_.sensors.at(device.index).id + "/" +
                                device_role_name(role) + "）：" + report.error->message);
    }
    if (!stopping_.load()) refresh(device);
  }
}

void Collector::run_operations(Device &device) {
  while (!stopping_) {
    DeviceOperation operation;
    ValidatedOperation plan;
    {
      std::unique_lock<std::mutex> lock(device.mutex);
      while (!stopping_ && device.pending.empty()) {
        if (!device.observation.mapping || !device.observation.online) device.operation_wake.wait(lock);
        else if (device.operation_wake.wait_until(lock, device.next_control_refresh) == std::cv_status::timeout) break;
      }
      if (stopping_) return;
      if (device.pending.empty()) {
        lock.unlock();
        refresh_control_attributes(device);
        continue;
      }
      auto queued = std::move(device.pending.front());
      device.pending.pop_front();
      auto &entry = device.operations.at(queued.id);
      device.running = Device::RunningOperation{
          queued.plan.kind, entry.report.route, entry.request.expected_device_generation, {}};
      entry.state = "running";
      entry.message = running_message(queued.plan.kind);
      operation = entry;
      plan = std::move(queued.plan);
    }
    execute_operation(device, operation, plan);
  }
}

void Collector::refresh(Device &device) {
  std::lock_guard<std::mutex> observation_lock(device.observation_mutex);
  DeviceObservation observation;
  try {
    observation = device.observer.observe(config_.iio_root, config_.sensors.at(device.index), config_.stale_after_ms);
  } catch (const std::exception &error) {
    observation.error = Error{"collector_failed", error.what()};
    observation.received_at = utc_now();
    log_error("collector", "观察传感器异常（" + config_.sensors.at(device.index).id + "）：" + error.what());
  }
  std::optional<FeatureObservation> feature_to_persist;
  std::string generation_to_persist;
  {
    std::lock_guard<std::mutex> lock(device.mutex);
    const auto &previous = device.observation;
    const bool identity_changed = observation.verified_device_identity != previous.verified_device_identity;
    if (identity_changed) {
      ++device.generation;
      device.control_attributes.clear();
      device.control_attribute_error.reset();
      device.control_stale = true;
      for (auto &stream : device.streams) {
        stream.stream_error.reset();
        stream.retry_after = {};
      }
    }
    if (!observation.online) {
      device.control_stale = true;
    }
    if (observation.online && (identity_changed || !previous.online)) {
      device.control_stale = true;
      device.next_control_refresh = std::chrono::steady_clock::now();
      device.operation_wake.notify_one();
    }
    if (!observation.verified_device_identity.empty()) {
      observation.device_generation = "device-" + run_id_ + "-" + std::to_string(device.index) + "-" +
          std::to_string(device.generation);
      if (!identity_changed) {
        for (const auto role : waveform_roles) {
          auto &current = observation.waveform(role);
          const auto &cached = previous.waveform(role);
          current.batch = cached.batch;
          current.manual_batch = cached.manual_batch;
          current.batch_observed_at = cached.batch_observed_at;
          current.cleanup_required = cached.cleanup_required;
        }
        // 手动特征缓存可跨非特征阶段保留，但已读到的过期年龄优先于缓存。
        if (!observation.feature.report.succeeded() && previous.feature.report.succeeded() &&
            observation.acquisition && observation.acquisition->state.feature_valid &&
            (!observation.feature.sample_age_ms || *observation.feature.sample_age_ms <
                 static_cast<std::uint64_t>(config_.stale_after_ms))) {
          observation.feature = previous.feature;
        }
      }
    }
    if (storage_ && observation.has_ready_features(config_.stale_after_ms)) {
      feature_to_persist = observation.feature;
      generation_to_persist = observation.device_generation;
    }
    device.observation = std::move(observation);
    device.stream_wake.notify_all();
  }
  if (storage_ && feature_to_persist) {
    storage_->record_periodic_feature(
        config_.sensors.at(device.index), *feature_to_persist, generation_to_persist);
  }
}

void Collector::refresh_control_attributes(Device &device, bool force) {
  DeviceMapping mapping;
  std::string identity;
  std::uint64_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(device.mutex);
    if ((!force && !device.pending.empty()) || !device.observation.online || !device.observation.mapping ||
        device.observation.verified_device_identity.empty()) return;
    const bool waveform_active = device.streams[0].active || device.streams[0].starting ||
        device.streams[1].active || device.streams[1].starting ||
        (device.observation.acquisition && device.observation.acquisition->state.busy &&
         (device.observation.acquisition->state.route == "raw" ||
          device.observation.acquisition->state.route == "sound"));
    if (!force && waveform_active && !device.control_stale &&
        !device.control_attributes.empty() && !device.control_attribute_error) {
      device.next_control_refresh = std::chrono::steady_clock::now() + control_refresh_interval;
      return;
    }
    mapping = *device.observation.mapping;
    identity = device.observation.verified_device_identity;
    generation = device.generation;
    device.next_control_refresh = std::chrono::steady_clock::now() + control_refresh_interval;
  }
  const bool abort_on_stop = !stopping_.load();
  Result<AttributeObservations> readings;
  try {
    readings = read_control_attributes(mapping, identity, [&]() {
      if (abort_on_stop && stopping_.load()) return true;
      if (force) return false;
      std::lock_guard<std::mutex> lock(device.mutex);
      return !device.pending.empty();
    });
  } catch (const std::exception &error) {
    readings.error = Error{"control_observation_failed", error.what()};
  }
  std::lock_guard<std::mutex> lock(device.mutex);
  if (device.generation != generation) return;
  if (readings.error && readings.error->code == "control_refresh_aborted") {
    if (device.control_stale || device.control_attributes.empty() || device.control_attribute_error)
      device.next_control_refresh = std::chrono::steady_clock::now();
    return;
  }
  device.control_attribute_error = std::move(readings.error);
  if (readings.data) {
    device.control_attributes = std::move(*readings.data);
    // A partially successful pass still needs a retry during a continuous stream.
    device.control_stale = std::any_of(device.control_attributes.begin(), device.control_attributes.end(),
        [](const auto &entry) { return !entry.second.text || entry.second.error.has_value(); });
  }
}

std::array<bool, 2> Collector::stream_owned_flags(const Device &device) const {
  std::array<bool, 2> flags{false, false};
  for (std::size_t r = 0; r < waveform_roles.size(); ++r) {
    const auto &slot = device.streams[r];
    if (!slot.enabled) continue;
    if (slot.active || slot.starting) {
      flags[r] = true;
      continue;
    }
    if (!slot.stream_error && device_selects_automatic_waveform(device.observation, slot.role)) {
      const auto buf_it = device.observation.properties.find(attribute_key(slot.role, "buffer/enable"));
      if (buf_it != device.observation.properties.end() && !buf_it->second.error && buf_it->second.text == "0")
        flags[r] = true;
    }
  }
  return flags;
}

std::optional<Error> Collector::request_binding_error(const Device &device, const OperationRequest &request) const {
  const auto &sensor = config_.sensors.at(device.index);
  if (request.expected_revision != sensor.revision)
    return Error{"revision_conflict", "配置修订已变化，请重新读取设备状态"};
  if (request.expected_device_generation != device.observation.device_generation)
    return Error{"device_generation_conflict", "设备已断开或重新注册，请重新读取状态"};
  return std::nullopt;
}

std::optional<Error> Collector::waveform_route_error(const Device &device, DeviceRole route, bool check_submission) const {
  const bool in_progress = check_submission && device.running &&
      device.running->kind == OperationKind::batch_capture &&
      device.running->route == route &&
      device.running->generation == device.observation.device_generation;
  const auto r_idx = waveform_role_index(route);
  const auto owned = stream_owned_flags(device)[r_idx];
  if (device.streams[r_idx].enabled && device.streams[r_idx].stream_error &&
      device_selects_automatic_waveform(device.observation, route))
    return device.streams[r_idx].stream_error;
  const auto error = waveform_readiness_error(device.observation, route, config_.sensors.at(device.index),
                                               config_, in_progress, owned);
  return error || !check_submission ? error : queue_error(device);
}

std::optional<Error> Collector::operation_readiness_error(const Device &device,
    const ValidatedOperation &plan, bool check_submission) const {
  std::optional<Error> error;
  switch (plan.kind) {
  case OperationKind::feature_capture:
    error = feature_readiness_error(device.observation, config_);
    break;
  case OperationKind::batch_capture:
    return waveform_route_error(device, plan.route, check_submission);
  case OperationKind::configuration:
    error = configuration_readiness_error(device.observation, config_.sensors.at(device.index),
                                          config_, plan, stream_owned_flags(device));
    break;
  case OperationKind::observation:
    break;
  }
  return error || !check_submission ? error : queue_error(device);
}

std::optional<Error> Collector::queue_error(const Device &device) const {
  if (stopping_) return Error{"service_stopping", "服务尚未启动或正在停止"};
  if (device.waiting_for_cleanup()) return Error{"operation_pending_cleanup", "上一任务仍在收尾"};
  if (device.pending.size() + (device.running ? 1u : 0u) >= 2)
    return Error{"device_busy", "该设备已有两项待处理任务"};
  if (device.operations.size() >= operation_limit && device.terminal_operations.empty())
    return Error{"operation_budget_exhausted", "设备任务记录已满"};
  return std::nullopt;
}

OperationReply Collector::submit_operation(std::size_t index, const OperationRequest &request) {
  if (index >= devices_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");

  // 1. 先检查功能类别与服务级开关，使未开放/未启用的功能稳定返回 501 unsupported。
  const auto target_kind = classify_operation_target(request);
  switch (target_kind) {
  case OperationTargetKind::firmware_update:
    return rejected(OperationDisposition::unsupported, "firmware_update_disabled", "OTA 固件升级尚未开放");
  case OperationTargetKind::unsupported:
    return rejected(OperationDisposition::unsupported, "operation_not_implemented", "不支持所请求的设备操作");
  case OperationTargetKind::feature_capture:
    if (!config_.enable_feature_capture)
      return rejected(OperationDisposition::unsupported, "feature_capture_disabled", "配置尚未启用特征单次采集");
    break;
  case OperationTargetKind::raw_capture:
    if (!config_.enable_raw_capture)
      return rejected(OperationDisposition::unsupported, "raw_capture_disabled", "配置尚未启用该路线采集");
    break;
  case OperationTargetKind::sound_capture:
    if (!config_.enable_sound_capture)
      return rejected(OperationDisposition::unsupported, "sound_capture_disabled", "配置尚未启用该路线采集");
    break;
  case OperationTargetKind::configuration:
    if (!config_.enable_configuration)
      return rejected(OperationDisposition::unsupported, "configuration_disabled", "配置尚未启用驱动参数修改");
    break;
  }

  // 2. 再检查值格式与请求元数据有效性，格式错误返回 400 invalid_request。
  const auto validated = validate_operation_request(request);
  if (!validated) {
    const auto &code = validated.error->code;
    const auto disp = (code == "invalid_request") ? OperationDisposition::invalid_request : OperationDisposition::unsupported;
    return {std::nullopt, validated.error, disp};
  }
  if (!valid_request_id(request.client_request_id) || request.expected_revision.empty() ||
      request.expected_revision.size() > 256 || request.expected_device_generation.empty() ||
      request.expected_device_generation.size() > 128)
    return rejected(OperationDisposition::invalid_request, "invalid_request", "需要有效的请求标识、配置修订和设备代次");

  const auto &plan = *validated.data;
  auto &device = *devices_[index];
  std::lock_guard<std::mutex> lock(device.mutex);
  const auto existing = device.request_ids.find(request.client_request_id);
  if (existing != device.request_ids.end()) {
    const auto &operation = device.operations.at(existing->second);
    if (!operation.request.same_parameters(request))
      return rejected(OperationDisposition::conflict, "request_id_conflict", "请求标识已绑定另一份参数、配置修订或设备代次");
    return {operation, std::nullopt, operation.state == "queued" || operation.state == "running" ?
        OperationDisposition::accepted : OperationDisposition::found};
  }
  if (const auto error = request_binding_error(device, request))
    return {std::nullopt, error, OperationDisposition::conflict};
  if (const auto error = operation_readiness_error(device, plan, true)) {
    auto disposition = OperationDisposition::conflict;
    if (error->code == "service_stopping") disposition = OperationDisposition::stopped;
    if (error->code == "operation_budget_exhausted") disposition = OperationDisposition::capacity_exhausted;
    return {std::nullopt, error, disposition};
  }

  // 按 FIFO 淘汰最早已结束的终态任务记录，使内存严格受限于 operation_limit 且长期运行不拒服。
  device.evict_terminal_for_capacity();

  const std::string prefix = plan.kind == OperationKind::configuration ? "config" :
      std::string(device_role_name(plan.route));
  DeviceOperation operation;
  operation.id = prefix + "-" + run_id_ + "-" + std::to_string(index) +
      "-" + std::to_string(++device.next_operation);
  operation.sensor_id = config_.sensors[index].id;
  operation.state = "queued";
  operation.message = queued_message(plan.kind);
  operation.submitted_at = utc_now();
  operation.request = request;
  if (operation.request.attribute_key.empty() && !operation.request.settings.empty())
    operation.request.attribute_key = "configuration";
  operation.report.route = plan.route;
  operation.report.kind = plan.kind;
  device.operations.emplace(operation.id, operation);
  device.request_ids.emplace(request.client_request_id, operation.id);
  device.pending.push_back(Device::QueuedEntry{operation.id, plan});
  device.operation_wake.notify_one();
  return {operation, std::nullopt, OperationDisposition::accepted};
}

Collector::PreparedExecution Collector::prepare_operation_execution(
    Device &device, const DeviceOperation &operation, const ValidatedOperation &plan) {
  PreparedExecution prep;
  {
    std::lock_guard<std::mutex> lock(device.mutex);
    prep.error = request_binding_error(device, operation.request);
    if (!prep.error) prep.error = operation_readiness_error(device, plan, false);
    if (!prep.error) {
      prep.mapping = *device.observation.mapping;
      prep.identity = device.observation.verified_device_identity;
    }
  }
  if (!prep.error && !device_identity_matches(prep.mapping, prep.identity)) {
    prep.error = Error{"device_generation_conflict", "执行前设备身份已变化"};
    refresh(device);
  }
  return prep;
}

Collector::OperationExecutionResult Collector::execute_feature_operation(
    Device &device, const DeviceOperation &operation,
    const DeviceMapping &mapping, const std::string &identity,
    const CaptureDeadlineObserver &on_deadline) {
  OperationExecutionResult out;
  auto outcome = executors_.feature ?
      executors_.feature(device.index, operation, stopping_, on_deadline) :
      capture_feature(mapping, config_.sensors.at(device.index), config_.stale_after_ms,
                      operation, stopping_, identity, on_deadline);
  out.report = std::move(outcome.report);
  out.feature = std::move(outcome.feature);
  if (!out.report.error && !out.feature)
    out.report.error = Error{"incomplete_feature_capture", "执行器未返回有效特征快照"};
  return out;
}

Collector::OperationExecutionResult Collector::execute_waveform_operation(
    Device &device, const DeviceOperation &operation, DeviceRole route,
    const DeviceMapping &mapping, const std::string &identity,
    const CaptureDeadlineObserver &on_deadline) {
  OperationExecutionResult out;
  WaveformCaptureOutcome outcome;
  const auto r_idx = waveform_role_index(route);
  auto &stream_slot = device.streams[r_idx];

  bool use_shared_stream = false;
  if (!executors_.waveform && stream_slot.enabled) {
    std::lock_guard<std::mutex> lock(device.mutex);
    use_shared_stream = stream_slot.active || stream_slot.starting ||
        device_selects_automatic_waveform(device.observation, route);
    if (use_shared_stream) {
      stream_slot.retry_after = {};
      device.stream_wake.notify_all();
    }
  }

  if (executors_.waveform) {
    outcome = executors_.waveform(device.index, operation, stopping_, on_deadline);
  } else if (use_shared_stream) {
    const auto ready_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    on_deadline(ready_deadline);
    {
      std::unique_lock<std::mutex> lock(device.mutex);
      device.stream_state_cv.wait_until(lock, ready_deadline, [&] {
        return stopping_.load() || stream_slot.active || stream_slot.stream_error.has_value() ||
               (!stream_slot.starting && !device_selects_automatic_waveform(device.observation, route));
      });
    }
    bool stream_ready = false;
    bool stream_still_claiming = false;
    std::optional<Error> startup_error;
    {
      std::lock_guard<std::mutex> lock(device.mutex);
      stream_ready = stream_slot.active;
      startup_error = stream_slot.stream_error;
      stream_still_claiming = stream_slot.starting ||
          device_selects_automatic_waveform(device.observation, route);
    }
    if (stream_ready) {
      outcome = stream_slot.controller.capture_manual(operation, stopping_, on_deadline);
    } else if (startup_error) {
      outcome.report.error = startup_error;
    } else if (stopping_.load()) {
      outcome.report.error = Error{"service_stopping", "服务正在停止"};
    } else if (stream_still_claiming) {
      outcome.report.error = Error{"capture_timeout", "等待共享自动波形流就绪超时"};
    } else {
      outcome = capture_waveform(mapping, operation, stopping_, identity, on_deadline);
    }
  } else {
    outcome = capture_waveform(mapping, operation, stopping_, identity, on_deadline);
  }

  out.report = std::move(outcome.report);
  out.batch = std::move(outcome.batch);
  if (!out.report.error &&
      (!out.batch || (route == DeviceRole::raw) !=
          std::holds_alternative<VibrationSamples>(out.batch->samples)))
    out.report.error = Error{"incomplete_waveform_batch", "执行器未返回该路线的完整波形批次"};
  return out;
}

Collector::OperationExecutionResult Collector::execute_configuration_operation(
    Device &device, const DeviceOperation &operation, const ValidatedOperation &plan,
    const DeviceMapping &mapping, const std::string &identity,
    const CaptureDeadlineObserver &on_deadline) {
  OperationExecutionResult out;
  struct StreamPauseGuard {
    Device &dev;
    std::array<bool, 2> paused;
    ~StreamPauseGuard() {
      if (!paused[0] && !paused[1]) return;
      {
        std::lock_guard<std::mutex> lock(dev.mutex);
        for (std::size_t r = 0; r < 2; ++r)
          if (paused[r]) dev.streams[r].paused_for_config = false;
      }
      dev.stream_wake.notify_all();
    }
  } pause_guard{device, plan.pauses_waveform_stream};

  if (plan.pauses_waveform_stream[0] || plan.pauses_waveform_stream[1]) {
    std::unique_lock<std::mutex> lock(device.mutex);
    for (std::size_t r = 0; r < 2; ++r)
      if (plan.pauses_waveform_stream[r]) device.streams[r].paused_for_config = true;
    device.stream_wake.notify_all();
    const bool quiesced = device.stream_state_cv.wait_for(lock, std::chrono::seconds{5}, [&] {
      return stopping_.load() ||
             ((!plan.pauses_waveform_stream[0] || (!device.streams[0].active && !device.streams[0].starting)) &&
              (!plan.pauses_waveform_stream[1] || (!device.streams[1].active && !device.streams[1].starting)));
    });
    if (!quiesced && !stopping_.load()) {
      out.report.error = Error{"device_busy", "等待自动波形流暂停超时，未修改时间戳时钟"};
      return out;
    }
  }

  if (executors_.configuration) {
    out.report = executors_.configuration(device.index, operation, plan.settings, stopping_, on_deadline);
    out.refresh_serial_controls = plan.uses_serial;
  } else {
    auto result = execute_configuration(mapping, config_.sensors.at(device.index),
                                        plan, stopping_, identity, on_deadline);
    out.report = std::move(result.report);
    out.refresh_serial_controls = result.modified_serial_settings;
  }
  return out;
}

Collector::OperationExecutionResult Collector::dispatch_operation_execution(
    Device &device, const DeviceOperation &operation, const ValidatedOperation &plan,
    const DeviceMapping &mapping, const std::string &identity,
    const CaptureDeadlineObserver &on_deadline) {
  switch (plan.kind) {
  case OperationKind::feature_capture:
    return execute_feature_operation(device, operation, mapping, identity, on_deadline);
  case OperationKind::batch_capture:
    return execute_waveform_operation(device, operation, plan.route, mapping, identity, on_deadline);
  case OperationKind::configuration:
    return execute_configuration_operation(device, operation, plan, mapping, identity, on_deadline);
  case OperationKind::observation:
    break;
  }
  OperationExecutionResult unsupported;
  unsupported.report.error = Error{"operation_not_implemented", "不支持所请求的设备操作"};
  return unsupported;
}

Collector::PendingStorageHandoff Collector::commit_operation_outcome(
    Device &device, const std::string &operation_id,
    const ValidatedOperation &plan, OperationExecutionResult &&executed) {
  PendingStorageHandoff handoff;
  std::lock_guard<std::mutex> lock(device.mutex);
  auto &observation = device.observation;
  auto &entry = device.operations.at(operation_id);
  const bool same_device = observation.device_generation == entry.request.expected_device_generation;
  if (!same_device && !executed.report.error)
    executed.report.error = Error{"device_generation_conflict", "执行期间设备身份变化"};
  executed.report.route = plan.route;
  executed.report.kind = plan.kind;
  finish_operation(executed.report);
  entry.report = std::move(executed.report);

  if (entry.report.succeeded()) {
    entry.state = "succeeded";
    entry.message = succeeded_message(plan.kind);
    if (plan.kind == OperationKind::batch_capture && executed.batch) {
      auto &waveform = observation.waveform(plan.route);
      entry.batch_id = executed.batch->id;
      waveform.manual_batch = executed.batch;
      handoff.waveform = executed.batch;
      waveform.batch = std::move(executed.batch);
      waveform.batch_observed_at = std::chrono::steady_clock::now();
    } else if (plan.kind == OperationKind::feature_capture && executed.feature) {
      observation.feature = std::move(*executed.feature);
      if (observation.feature.report.after_state)
        observation.acquisition = observation.feature.report.after_state;
      handoff.feature = observation.feature;
      handoff.device_generation = observation.device_generation;
    } else if (plan.kind == OperationKind::configuration) {
      for (auto &stream : device.streams) {
        stream.stream_error.reset();
        stream.retry_after = {};
      }
      device.stream_wake.notify_all();
    }
  } else {
    entry.state = "failed";
    entry.message = entry.report.error->message;
    if (same_device && plan.kind == OperationKind::batch_capture && entry.report.cleanup_required)
      observation.waveform(plan.route).cleanup_required = true;
  }
  device.record_terminal(operation_id);
  device.running.reset();
  return handoff;
}

void Collector::persist_operation_outcome(
    std::size_t sensor_index, DeviceRole route,
    const std::string &operation_id, const PendingStorageHandoff &handoff) {
  if (!storage_) return;
  const auto &sensor_cfg = config_.sensors.at(sensor_index);
  if (handoff.waveform) {
    storage_->record_waveform(sensor_cfg, route, handoff.waveform);
  } else if (handoff.feature) {
    storage_->record_manual_feature(sensor_cfg, *handoff.feature, handoff.device_generation, operation_id);
  }
}

void Collector::execute_operation(Device &device, const DeviceOperation &operation, const ValidatedOperation &plan) {
  OperationExecutionResult executed;
  executed.report.route = plan.route;
  executed.report.kind = plan.kind;

  const auto prepared = prepare_operation_execution(device, operation, plan);
  if (prepared.error) {
    executed.report.error = prepared.error;
  } else {
    const auto on_deadline = [&](std::chrono::steady_clock::time_point deadline) {
      std::lock_guard<std::mutex> lock(device.mutex);
      if (device.running) device.running->deadline = deadline;
    };
    try {
      executed = dispatch_operation_execution(device, operation, plan,
                                              prepared.mapping, prepared.identity, on_deadline);
    } catch (const std::exception &error) {
      executed.report.error = Error{"operation_failed", error.what()};
      if (plan.kind == OperationKind::batch_capture) executed.report.cleanup_required = true;
      log_error("collector", "设备任务异常（" + operation.id + "）：" + error.what());
    } catch (...) {
      executed.report.error = Error{"operation_failed", "设备操作执行器异常"};
      if (plan.kind == OperationKind::batch_capture) executed.report.cleanup_required = true;
      log_error("collector", "设备任务未知异常：" + operation.id);
    }

    refresh(device);
    if (executed.refresh_serial_controls && !stopping_.load()) {
      refresh_control_attributes(device, true);
    }
  }

  const auto handoff = commit_operation_outcome(device, operation.id, plan, std::move(executed));
  persist_operation_outcome(device.index, plan.route, operation.id, handoff);
}

OperationReply Collector::operation(std::size_t index, const std::string &id) const {
  if (index >= devices_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");
  const auto &device = *devices_[index];
  std::lock_guard<std::mutex> lock(device.mutex);
  const auto found = device.operations.find(id);
  if (found == device.operations.end())
    return rejected(OperationDisposition::not_found, "operation_not_found", "该传感器没有此任务");
  auto entry = found->second;
  if (entry.state == "running" && device.waiting_for_cleanup())
    entry.message = cleanup_waiting_message(entry.report.kind);
  return {std::move(entry), std::nullopt, OperationDisposition::found};
}

DeviceObservation Collector::observation(std::size_t sensor_index) const {
  const auto &device = *devices_.at(sensor_index);
  std::lock_guard<std::mutex> lock(device.mutex);
  auto snapshot = device.observation;
  for (const auto &attribute : device.control_attributes)
    snapshot.properties.insert_or_assign(attribute.first, attribute.second);
  snapshot.control_attribute_error = device.control_attribute_error;

  const auto is_kind_busy = [&](OperationKind kind, std::optional<DeviceRole> role = std::nullopt) {
    if (device.running && device.running->kind == kind &&
        (!role || device.running->route == *role) &&
        device.running->generation == snapshot.device_generation)
      return true;
    return std::any_of(device.pending.begin(), device.pending.end(), [&](const Device::QueuedEntry &queued) {
      const auto &op = device.operations.at(queued.id);
      return queued.plan.kind == kind && (!role || queued.plan.route == *role) &&
             op.request.expected_device_generation == snapshot.device_generation;
    });
  };

  snapshot.feature.busy = is_kind_busy(OperationKind::feature_capture);
  snapshot.feature.capture.supported = true;
  auto feat_err = feature_readiness_error(snapshot, config_);
  if (!feat_err) feat_err = queue_error(device);
  snapshot.feature.capture.unavailable = std::move(feat_err);

  snapshot.configuration_busy = is_kind_busy(OperationKind::configuration);
  snapshot.configuration.supported = true;
  auto cfg_err = configuration_readiness_error(snapshot, config_.sensors.at(sensor_index),
                                               config_, std::nullopt, stream_owned_flags(device));
  if (!cfg_err) cfg_err = queue_error(device);
  snapshot.configuration.unavailable = std::move(cfg_err);

  for (std::size_t r = 0; r < waveform_roles.size(); ++r) {
    const auto role = waveform_roles[r];
    auto &waveform = snapshot.waveform(role);
    const bool running = device.running && device.running->kind == OperationKind::batch_capture &&
        device.running->route == role && device.running->generation == snapshot.device_generation;
    waveform.busy = is_kind_busy(OperationKind::batch_capture, role);
    waveform.streaming = device.streams[r].active;
    waveform.stream_error = device.streams[r].stream_error;
    waveform.waiting_cleanup = running && device.waiting_for_cleanup();
    waveform.capture.supported = model_supports_role(config_.sensors.at(sensor_index).model, role);
    waveform.capture.unavailable = waveform_route_error(device, role, true);
  }
  return snapshot;
}

std::vector<DeviceObservation> Collector::observations() const {
  std::vector<DeviceObservation> result;
  result.reserve(devices_.size());
  for (std::size_t index = 0; index < devices_.size(); ++index)
    result.push_back(observation(index));
  return result;
}

ServiceReadiness Collector::readiness() const {
  ServiceReadiness result;
  result.configured_sensors = devices_.size();
  for (const auto &device : devices_) {
    std::lock_guard<std::mutex> lock(device->mutex);
    const auto &snapshot = device->observation;
    const bool manual_acquiring = device->running && device->running->deadline &&
        (device->running->kind == OperationKind::batch_capture ||
         device->running->kind == OperationKind::feature_capture) &&
        snapshot.mapping && snapshot.online &&
        snapshot.device_generation == device->running->generation && !device->waiting_for_cleanup() &&
        config_.capture_enabled(device->running->route) &&
        (device->running->route == DeviceRole::feature ||
         !snapshot.waveform(device->running->route).cleanup_required);
    const bool stream_acquiring = snapshot.mapping && snapshot.online &&
        ((device->streams[0].active && !snapshot.raw.cleanup_required) ||
         (device->streams[1].active && !snapshot.sound.cleanup_required));
    const bool acquiring = manual_acquiring || stream_acquiring;
    if (acquiring) ++result.acquiring_sensors;

    const bool fresh_waveform = std::any_of(waveform_roles.begin(), waveform_roles.end(), [&](DeviceRole role) {
      return config_.capture_enabled(role) && snapshot.has_fresh_waveform(role, config_.stale_after_ms);
    });
    const bool idle_off_ready = snapshot.mapping && snapshot.online && !snapshot.error &&
        snapshot.acquisition && snapshot.acquisition->state.connection == "ready" &&
        snapshot.acquisition->state.applied_mode == "off" && !snapshot.acquisition->state.config_pending();

    if (snapshot.has_ready_features(config_.stale_after_ms) || acquiring || fresh_waveform || idle_off_ready)
      ++result.ready_sensors;
  }
  return result;
}

} // namespace edgesense
