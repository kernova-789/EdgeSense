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

struct OperationMessages {
  const char *queued;
  const char *running;
  const char *succeeded;
};

OperationMessages operation_messages(OperationKind kind) {
  switch (kind) {
  case OperationKind::feature_capture:
    return {"特征单次采集已排队", "正在执行特征单次采集", "特征单次采集已完成"};
  case OperationKind::batch_capture:
    return {"波形采集已排队", "正在执行波形采集", "波形采集已完成"};
  case OperationKind::configuration:
    return {"驱动参数配置已排队", "正在应用驱动参数配置", "驱动参数配置已生效"};
  case OperationKind::observation: break;
  }
  return {"设备操作已排队", "正在执行设备操作", "设备操作已完成"};
}

// 每台设备一条队列。所有调用均持有 Device::mutex，执行器只接收出队时的快照。
// 任务内容只存一次，两个索引分别服务于查询和幂等重试。仅已结束的任务参与淘汰。
class OperationQueue {
public:
  bool has_pending() const { return !pending_.empty(); }

  std::optional<Error> capacity_error() const {
    if (waiting_for_cleanup()) return Error{"operation_pending_cleanup", "上一任务仍在收尾"};
    if (pending_.size() + (running_ ? 1u : 0u) >= 2)
      return Error{"device_busy", "该设备已有两项待处理任务"};
    if (records_.size() >= operation_limit && completed_.empty())
      return Error{"operation_budget_exhausted", "设备任务记录已满"};
    return std::nullopt;
  }

  std::optional<OperationReply> retry(const OperationRequest &request) const {
    const auto found = requests_.find(request.client_request_id);
    if (found == requests_.end()) return std::nullopt;
    const auto &op = records_.at(found->second);
    if (!op.request.same_parameters(request))
      return rejected(OperationDisposition::conflict, "request_id_conflict", "请求标识已绑定另一份参数、配置修订或设备代次");
    const bool pending = op.state == "queued" || op.state == "running";
    return OperationReply{op, std::nullopt, pending ? OperationDisposition::accepted : OperationDisposition::found};
  }

  OperationReply lookup(const std::string &id) const {
    const auto found = records_.find(id);
    if (found == records_.end())
      return rejected(OperationDisposition::not_found, "operation_not_found", "该传感器没有此任务");
    auto op = found->second;
    if (op.state == "running" && waiting_for_cleanup())
      op.message = op.report.kind == OperationKind::configuration ? "参数配置仍在等待收尾" : "采集任务仍在收尾";
    return {std::move(op), std::nullopt, OperationDisposition::found};
  }

  DeviceOperation enqueue(const std::string &sensor, const std::string &prefix,
                          const OperationRequest &request, ValidatedOperation plan) {
    if (records_.size() >= operation_limit) {
      const auto &oldest = completed_.front();
      requests_.erase(records_.at(oldest).request.client_request_id);
      records_.erase(oldest);
      completed_.pop_front();
    }
    const auto id = prefix + std::to_string(++sequence_);
    auto &op = records_[id];
    op.id = id;
    op.sensor_id = sensor;
    op.state = "queued";
    op.message = operation_messages(plan.kind).queued;
    op.submitted_at = utc_now();
    op.request = request;
    if (op.request.attribute_key.empty() && !request.settings.empty()) op.request.attribute_key = "configuration";
    op.report.route = plan.route;
    op.report.kind = plan.kind;
    requests_.emplace(request.client_request_id, id);
    pending_.emplace_back(id, std::move(plan));
    return op;
  }

  std::pair<DeviceOperation, ValidatedOperation> start_next() {
    auto [id, plan] = std::move(pending_.front());
    pending_.pop_front();
    auto &op = records_.at(id);
    op.state = "running";
    op.message = operation_messages(plan.kind).running;
    running_ = &op;
    return {op, std::move(plan)};
  }

  const OperationReport &finish(OperationReport report, const std::string &batch_id) {
    auto &op = *running_;
    report.route = op.report.route;
    report.kind = op.report.kind;
    op.report = std::move(report);
    complete(op, batch_id);
    running_ = nullptr;
    deadline_.reset();
    return op.report;
  }

  void cancel_pending() {
    for (const auto &item : pending_) {
      auto &op = records_.at(item.first);
      op.report.error = Error{"service_stopping", "服务停止，尚未执行操作"};
      complete(op);
    }
    pending_.clear();
  }

  void set_deadline(std::chrono::steady_clock::time_point deadline) {
    if (running_) deadline_ = deadline;
  }

  bool waiting_for_cleanup() const {
    return deadline_ && std::chrono::steady_clock::now() >= *deadline_;
  }

  const DeviceOperation *running(const std::string &generation) const {
    return running_ && running_->request.expected_device_generation == generation ? running_ : nullptr;
  }

  bool busy(const std::string &generation, OperationKind kind, std::optional<DeviceRole> route = {}) const {
    const auto matches = [&](const DeviceOperation &op) {
      return op.request.expected_device_generation == generation && op.report.kind == kind &&
             (!route || op.report.route == *route);
    };
    return (running_ && matches(*running_)) || std::any_of(pending_.begin(), pending_.end(),
        [&](const auto &item) { return matches(records_.at(item.first)); });
  }

  bool acquiring(const DeviceObservation &snapshot, const CollectionConfig &config) const {
    const auto *op = running(snapshot.device_generation);
    if (!op || !deadline_ || waiting_for_cleanup()) return false;
    const auto role = op->report.route;
    return (op->report.kind == OperationKind::batch_capture || op->report.kind == OperationKind::feature_capture) &&
        config.capture_enabled(role) && (role == DeviceRole::feature || !snapshot.waveform(role).cleanup_required);
  }

private:
  void complete(DeviceOperation &op, const std::string &batch_id = {}) {
    finish_operation(op.report);
    op.state = op.report.succeeded() ? "succeeded" : "failed";
    op.message = op.report.error ? op.report.error->message : operation_messages(op.report.kind).succeeded;
    if (op.report.succeeded()) op.batch_id = batch_id;
    completed_.push_back(op.id);
  }

  std::uint64_t sequence_ = 0;
  std::map<std::string, DeviceOperation> records_;
  std::map<std::string, std::string> requests_;
  std::deque<std::string> completed_;
  std::deque<std::pair<std::string, ValidatedOperation>> pending_;
  // map 插入不会移动节点。运行中的记录不会被淘汰，finish 后立即解除引用。
  DeviceOperation *running_ = nullptr;
  std::optional<std::chrono::steady_clock::time_point> deadline_;
};

} // namespace

struct Collector::Device {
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
    for (std::size_t r = 0; r < waveform_roles.size(); ++r) streams[r].role = waveform_roles[r];
  }

  bool capturing(DeviceRole route) const {
    const auto *op = tasks.running(observation.device_generation);
    return op && op->report.kind == OperationKind::batch_capture && op->report.route == route;
  }

  bool needs_control_refresh() const {
    return control_stale || control_attributes.empty() || control_attribute_error.has_value();
  }

  void clear_stream_errors() {
    for (auto &stream : streams) {
      stream.stream_error.reset();
      stream.retry_after = {};
    }
  }

  const std::size_t index;
  SensorObserver observer;
  std::mutex observation_mutex; // 串行观察及快照发布，不参与波形收流。
  std::thread observer_worker;
  std::thread operation_worker;
  std::array<RouteStreamSlot, waveform_roles.size()> streams;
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
  OperationQueue tasks;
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

Collector::Collector(CollectionConfig config, WaveformExecutor waveform_executor)
    : Collector(std::move(config), Executors{std::move(waveform_executor), {}, {}, {}}) {}

Collector::Collector(CollectionConfig config, Executors executors)
    : config_(std::move(config)), executors_(std::move(executors)),
      run_id_(generate_run_id()) {
  const bool allow_stream_worker = !executors_.waveform || static_cast<bool>(executors_.stream);
  for (std::size_t index = 0; index < config_.sensors.size(); ++index) {
    auto device = std::make_unique<Device>(index);
    const auto &model = config_.sensors[index].model;
    for (auto &slot : device->streams)
      slot.enabled = allow_stream_worker && config_.capture_enabled(slot.role) && model_supports_role(model, slot.role);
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
      device->tasks.cancel_pending();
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
  const auto &sensor = config_.sensors.at(device.index);
  const auto prefix = std::string("auto-") + device_role_name(role) + "-" + run_id_ + "-" + std::to_string(device.index);
  while (!stopping_) {
    std::unique_lock<std::mutex> start_lock(device.mutex);
    const auto &snapshot = device.observation;
    while (!stopping_) {
      if (slot.paused_for_config || snapshot.verified_device_identity.empty() ||
          !device_selects_automatic_waveform(snapshot, role))
        device.stream_wake.wait(start_lock);
      else if (std::chrono::steady_clock::now() < slot.retry_after)
        device.stream_wake.wait_until(start_lock, slot.retry_after);
      else break;
    }
    if (stopping_) return;
    const auto mapping = *snapshot.mapping;
    const auto identity = snapshot.verified_device_identity;
    const auto generation = device.generation;
    const auto token = snapshot.device_generation;
    slot.starting = true;
    slot.stream_error.reset();
    device.stream_state_cv.notify_all();
    start_lock.unlock();

    const auto keep_running = [&]() {
      std::lock_guard<std::mutex> lock(device.mutex);
      if (stopping_.load() || slot.paused_for_config || device.generation != generation) return false;
      return device_retaining_waveform_stream(device.observation, role);
    };

    const auto on_automatic_batch = [&](std::shared_ptr<const WaveformBatch> batch) {
      {
        std::lock_guard<std::mutex> lock(device.mutex);
        if (device.generation != generation) return;
        auto &waveform = device.observation.waveform(role);
        waveform.batch = batch;
        waveform.batch_observed_at = std::chrono::steady_clock::now();
      }
      if (storage_ && batch) storage_->record_waveform(sensor, role, std::move(batch));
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
          executors_.stream(device.index, role, sensor.revision, token, prefix,
                            stopping_, keep_running, on_automatic_batch, on_state_change) :
          slot.controller.run(mapping, role, sensor.revision, token, prefix,
                              identity, stopping_, keep_running, on_automatic_batch, on_state_change);
    } catch (const std::exception &error) {
      report.error = Error{"stream_failed", error.what()};
      report.cleanup_required = true;
      log_error("collector", "自动波形流异常（" + sensor.id + "/" + device_role_name(role) + "）：" + error.what());
    } catch (...) {
      report.error = Error{"stream_failed", "连续波形流执行器异常"};
      report.cleanup_required = true;
      log_error("collector", "自动波形流未知异常：" + sensor.id);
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
      log_warn("collector", "连续波形流退出并将退避重试（" + sensor.id + "/" +
                           device_role_name(role) + "）：" + report.error->message);
    }
    if (!stopping_.load()) refresh(device);
  }
}

void Collector::run_operations(Device &device) {
  while (!stopping_) {
    std::unique_lock<std::mutex> lock(device.mutex);
    while (!stopping_ && !device.tasks.has_pending()) {
      if (!device.observation.mapping || !device.observation.online) device.operation_wake.wait(lock);
      else if (device.operation_wake.wait_until(lock, device.next_control_refresh) == std::cv_status::timeout) break;
    }
    if (stopping_) return;
    if (!device.tasks.has_pending()) {
      lock.unlock();
      refresh_control_attributes(device);
      continue;
    }
    auto [operation, plan] = device.tasks.start_next();
    lock.unlock();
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
      device.clear_stream_errors();
    }
    if (!observation.online) device.control_stale = true;
    if (observation.online && (identity_changed || !previous.online)) {
      device.control_stale = true;
      device.next_control_refresh = std::chrono::steady_clock::now();
      device.operation_wake.notify_one();
    }
    if (!observation.verified_device_identity.empty())
      observation.device_generation = "device-" + run_id_ + "-" + std::to_string(device.index) + "-" +
          std::to_string(device.generation);
    if (!identity_changed && !observation.verified_device_identity.empty()) {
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
    if ((!force && device.tasks.has_pending()) || !device.observation.online || !device.observation.mapping ||
        device.observation.verified_device_identity.empty()) return;
    const bool waveform_active = std::any_of(device.streams.begin(), device.streams.end(),
        [](const auto &slot) { return slot.active || slot.starting; }) ||
        (device.observation.acquisition && device.observation.acquisition->state.busy &&
         (device.observation.acquisition->state.route == "raw" ||
          device.observation.acquisition->state.route == "sound"));
    if (!force && waveform_active && !device.needs_control_refresh()) {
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
      return device.tasks.has_pending();
    });
  } catch (const std::exception &error) {
    readings.error = Error{"control_observation_failed", error.what()};
  }
  std::lock_guard<std::mutex> lock(device.mutex);
  if (device.generation != generation) return;
  if (readings.error && readings.error->code == "control_refresh_aborted") {
    if (device.needs_control_refresh())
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

bool Collector::stream_owned(const Device &device, std::size_t index) const {
  const auto &slot = device.streams[index];
  if (!slot.enabled) return false;
  if (slot.active || slot.starting) return true;
  return !slot.stream_error && device_selects_automatic_waveform(device.observation, slot.role) &&
      attribute_text(device.observation.properties, attribute_key(slot.role, "buffer/enable")) == "0";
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
  const auto index = waveform_role_ordinal(route).value();
  const auto &slot = device.streams[index];
  if (slot.enabled && slot.stream_error && device_selects_automatic_waveform(device.observation, route))
    return slot.stream_error;
  const bool in_progress = check_submission && device.capturing(route);
  const auto error = waveform_readiness_error(device.observation, route, config_.sensors.at(device.index),
                                               config_, in_progress, stream_owned(device, index));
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
  case OperationKind::configuration: {
    std::array<bool, waveform_roles.size()> owned{};
    for (std::size_t r = 0; r < owned.size(); ++r) owned[r] = stream_owned(device, r);
    error = configuration_readiness_error(device.observation, config_.sensors.at(device.index), config_, &plan, owned);
    break;
  }
  case OperationKind::observation:
    break;
  }
  return error || !check_submission ? error : queue_error(device);
}

std::optional<Error> Collector::queue_error(const Device &device) const {
  if (stopping_) return Error{"service_stopping", "服务尚未启动或正在停止"};
  return device.tasks.capacity_error();
}

OperationReply Collector::submit_operation(std::size_t index, const OperationRequest &request) {
  if (index >= devices_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");

  auto validated = validate_operation_request(request, config_);
  if (!validated) {
    const auto &code = validated.error->code;
    const auto disp = (code == "invalid_request") ? OperationDisposition::invalid_request : OperationDisposition::unsupported;
    return {std::nullopt, validated.error, disp};
  }
  if (!valid_request_id(request.client_request_id) || request.expected_revision.empty() ||
      request.expected_revision.size() > 256 || request.expected_device_generation.empty() ||
      request.expected_device_generation.size() > 128)
    return rejected(OperationDisposition::invalid_request, "invalid_request", "需要有效的请求标识、配置修订和设备代次");

  auto &plan = *validated.data;
  auto &device = *devices_[index];
  std::lock_guard<std::mutex> lock(device.mutex);
  // 已受理的请求即使在队列满或设备状态变化后也应返回原任务。
  if (auto previous = device.tasks.retry(request)) return std::move(*previous);
  if (const auto error = request_binding_error(device, request))
    return {std::nullopt, error, OperationDisposition::conflict};
  if (const auto error = operation_readiness_error(device, plan, true)) {
    auto disposition = OperationDisposition::conflict;
    if (error->code == "service_stopping") disposition = OperationDisposition::stopped;
    if (error->code == "operation_budget_exhausted") disposition = OperationDisposition::capacity_exhausted;
    return {std::nullopt, error, disposition};
  }

  const std::string kind = plan.kind == OperationKind::configuration ? "config" : device_role_name(plan.route);
  const auto prefix = kind + "-" + run_id_ + "-" + std::to_string(index) + "-";
  auto operation = device.tasks.enqueue(config_.sensors[index].id, prefix, request, std::move(plan));
  device.operation_wake.notify_one();
  return {std::move(operation), std::nullopt, OperationDisposition::accepted};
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

WaveformCaptureOutcome Collector::execute_waveform_operation(Device &device, const DeviceOperation &operation,
    const PreparedExecution &prepared, const CaptureDeadlineObserver &on_deadline) {
  if (executors_.waveform) return executors_.waveform(device.index, operation, stopping_, on_deadline);
  const auto route = operation.report.route;
  auto &slot = device.streams[waveform_role_ordinal(route).value()];
  const auto selected = [&] { return device_selects_automatic_waveform(device.observation, route); };
  bool use_shared_stream = false;
  if (slot.enabled) {
    std::lock_guard<std::mutex> lock(device.mutex);
    use_shared_stream = slot.active || slot.starting || selected();
    if (use_shared_stream) {
      slot.retry_after = {};
      device.stream_wake.notify_all();
    }
  }

  if (use_shared_stream) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    on_deadline(deadline);
    {
      std::unique_lock<std::mutex> lock(device.mutex);
      device.stream_state_cv.wait_until(lock, deadline, [&] {
        return stopping_.load() || slot.active || slot.stream_error || (!slot.starting && !selected());
      });
    }
    std::unique_lock<std::mutex> lock(device.mutex);
    if (slot.active) {
      lock.unlock();
      return slot.controller.capture_manual(operation, stopping_, on_deadline);
    }
    WaveformCaptureOutcome failed;
    if (slot.stream_error) failed.report.error = slot.stream_error;
    else if (stopping_) failed.report.error = Error{"service_stopping", "服务正在停止"};
    else if (slot.starting || selected()) failed.report.error = Error{"capture_timeout", "等待共享自动波形流就绪超时"};
    if (failed.report.error) return failed;
    // 等待期间自动调度已退出，仍可按普通单批请求执行。
  }
  return capture_waveform(prepared.mapping, operation, stopping_, prepared.identity, on_deadline);
}

ConfigurationOutcome Collector::execute_configuration_operation(Device &device, const DeviceOperation &operation,
    const ValidatedOperation &plan, const PreparedExecution &prepared, const CaptureDeadlineObserver &on_deadline) {
  struct StreamPauseGuard {
    Device &dev;
    const std::array<bool, waveform_roles.size()> &paused;
    bool needed() const { return std::find(paused.begin(), paused.end(), true) != paused.end(); }

    void set_paused(bool value) const {
      for (std::size_t i = 0; i < paused.size(); ++i)
        if (paused[i]) dev.streams[i].paused_for_config = value;
    }

    bool quiesced() const {
      for (std::size_t i = 0; i < paused.size(); ++i)
        if (paused[i] && (dev.streams[i].active || dev.streams[i].starting)) return false;
      return true;
    }

    ~StreamPauseGuard() {
      if (!needed()) return;
      {
        std::lock_guard<std::mutex> lock(dev.mutex);
        set_paused(false);
      }
      dev.stream_wake.notify_all();
    }
  } pause_guard{device, plan.pauses_waveform_stream};

  if (pause_guard.needed()) {
    std::unique_lock<std::mutex> lock(device.mutex);
    pause_guard.set_paused(true);
    device.stream_wake.notify_all();
    const bool quiesced = device.stream_state_cv.wait_for(lock, std::chrono::seconds{5}, [&] {
      return stopping_.load() || pause_guard.quiesced();
    });
    if (!quiesced && !stopping_.load()) {
      ConfigurationOutcome failed;
      failed.report.error = Error{"device_busy", "等待自动波形流暂停超时，未修改时间戳时钟"};
      return failed;
    }
  }

  if (executors_.configuration)
    return {executors_.configuration(device.index, operation, plan.settings, stopping_, on_deadline), plan.uses_serial};
  return execute_configuration(prepared.mapping, config_.sensors.at(device.index),
                               plan, stopping_, prepared.identity, on_deadline);
}

// 各执行器返回本路线的结果，只在这里转换一次并检查是否缺少采集数据。
Collector::OperationExecutionResult Collector::dispatch_operation_execution(Device &device,
    const DeviceOperation &operation, const ValidatedOperation &plan, const PreparedExecution &prepared,
    const CaptureDeadlineObserver &on_deadline) {
  switch (plan.kind) {
  case OperationKind::feature_capture: {
    auto result = executors_.feature ?
        executors_.feature(device.index, operation, stopping_, on_deadline) :
        capture_feature(prepared.mapping, config_.sensors.at(device.index), config_.stale_after_ms,
                        operation, stopping_, prepared.identity, on_deadline);
    if (!result.report.error && !result.feature)
      result.report.error = Error{"incomplete_feature_capture", "执行器未返回有效特征快照"};
    return {std::move(result.report), {}, std::move(result.feature)};
  }
  case OperationKind::batch_capture: {
    auto result = execute_waveform_operation(device, operation, prepared, on_deadline);
    if (!result.report.error && (!result.batch ||
        (plan.route == DeviceRole::raw) != std::holds_alternative<VibrationSamples>(result.batch->samples)))
      result.report.error = Error{"incomplete_waveform_batch", "执行器未返回该路线的完整波形批次"};
    return {std::move(result.report), std::move(result.batch), {}};
  }
  case OperationKind::configuration: {
    auto result = execute_configuration_operation(device, operation, plan, prepared, on_deadline);
    return {std::move(result.report), {}, {}, result.modified_serial_settings};
  }
  case OperationKind::observation:
    break;
  }
  OperationExecutionResult unsupported;
  unsupported.report.error = Error{"operation_not_implemented", "不支持所请求的设备操作"};
  return unsupported;
}

void Collector::commit_operation_outcome(Device &device, const DeviceOperation &operation,
                                         OperationExecutionResult executed) {
  const auto kind = operation.report.kind;
  const auto route = operation.report.route;
  const auto &generation = operation.request.expected_device_generation;
  std::unique_lock<std::mutex> lock(device.mutex);
  auto &observation = device.observation;
  const bool same_device = observation.device_generation == generation;
  if (!same_device && !executed.report.error)
    executed.report.error = Error{"device_generation_conflict", "执行期间设备身份变化"};
  const auto &report = device.tasks.finish(std::move(executed.report), executed.batch ? executed.batch->id : "");
  if (!report.succeeded()) {
    if (same_device && kind == OperationKind::batch_capture && report.cleanup_required)
      observation.waveform(route).cleanup_required = true;
    return;
  }

  if (executed.batch) {
    auto &waveform = observation.waveform(route);
    waveform.batch = waveform.manual_batch = executed.batch;
    waveform.batch_observed_at = std::chrono::steady_clock::now();
  } else if (executed.feature) {
    if (storage_) observation.feature = *executed.feature;
    else observation.feature = std::move(*executed.feature);
    if (observation.feature.report.after_state)
      observation.acquisition = observation.feature.report.after_state;
  } else if (kind == OperationKind::configuration) {
    device.clear_stream_errors();
    device.stream_wake.notify_all();
  }
  lock.unlock();

  // 入库只使用本次任务的结果，不重新读取可能已被下一批覆盖的缓存。
  if (!storage_) return;
  const auto &sensor = config_.sensors.at(device.index);
  if (executed.batch) storage_->record_waveform(sensor, route, std::move(executed.batch));
  else if (executed.feature) storage_->record_manual_feature(sensor, *executed.feature, generation, operation.id);
}

void Collector::execute_operation(Device &device, const DeviceOperation &operation, const ValidatedOperation &plan) {
  OperationExecutionResult executed;
  const auto prepared = prepare_operation_execution(device, operation, plan);
  if (prepared.error) {
    executed.report.error = prepared.error;
  } else {
    const auto on_deadline = [&](std::chrono::steady_clock::time_point deadline) {
      std::lock_guard<std::mutex> lock(device.mutex);
      device.tasks.set_deadline(deadline);
    };
    try {
      executed = dispatch_operation_execution(device, operation, plan, prepared, on_deadline);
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

  commit_operation_outcome(device, operation, std::move(executed));
}

OperationReply Collector::operation(std::size_t index, const std::string &id) const {
  if (index >= devices_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");
  const auto &device = *devices_[index];
  std::lock_guard<std::mutex> lock(device.mutex);
  return device.tasks.lookup(id);
}

DeviceObservation Collector::observation(std::size_t sensor_index) const {
  const auto &device = *devices_.at(sensor_index);
  std::lock_guard<std::mutex> lock(device.mutex);
  auto snapshot = device.observation;
  for (const auto &attribute : device.control_attributes)
    snapshot.properties.insert_or_assign(attribute.first, attribute.second);
  snapshot.control_attribute_error = device.control_attribute_error;

  const auto &sensor = config_.sensors.at(sensor_index);
  const auto availability = [&](std::optional<Error> error) -> CaptureAvailability {
    if (!error) error = queue_error(device);
    return {true, std::move(error)};
  };
  snapshot.feature.busy = device.tasks.busy(snapshot.device_generation, OperationKind::feature_capture);
  snapshot.feature.capture = availability(feature_readiness_error(snapshot, config_));
  snapshot.configuration_busy = device.tasks.busy(snapshot.device_generation, OperationKind::configuration);
  snapshot.configuration = availability(configuration_readiness_error(snapshot, sensor, config_));

  for (std::size_t r = 0; r < waveform_roles.size(); ++r) {
    const auto role = waveform_roles[r];
    auto &waveform = snapshot.waveform(role);
    waveform.busy = device.tasks.busy(snapshot.device_generation, OperationKind::batch_capture, role);
    waveform.streaming = device.streams[r].active;
    waveform.stream_error = device.streams[r].stream_error;
    waveform.waiting_cleanup = device.capturing(role) && device.tasks.waiting_for_cleanup();
    waveform.capture.supported = model_supports_role(sensor.model, role);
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
    const bool acquiring = snapshot.mapping && snapshot.online &&
        (device->tasks.acquiring(snapshot, config_) ||
         std::any_of(device->streams.begin(), device->streams.end(), [&](const auto &slot) {
           return slot.active && !snapshot.waveform(slot.role).cleanup_required;
         }));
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
