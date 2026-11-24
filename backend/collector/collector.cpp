#include "collector/collector.hpp"
#include "sensor/sensor.hpp"
#include "sensor/catalog.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>

namespace edgesense {
namespace {
constexpr std::size_t operation_limit = 1024;
constexpr auto control_refresh_interval = std::chrono::seconds{30};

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
} // namespace

struct Collector::Device {
  struct RunningOperation {
    DeviceRole route;
    std::string generation;
    std::optional<std::chrono::steady_clock::time_point> deadline;
  };
  explicit Device(std::size_t index) : index(index) {
    observation.received_at = utc_now();
    observation.error = Error{"initializing", "等待首次设备发现和有效采样"};
  }

  bool waiting_for_cleanup() const {
    return running && running->deadline && std::chrono::steady_clock::now() >= *running->deadline;
  }

  const std::size_t index;
  SensorObserver observer;
  std::mutex observation_mutex; // 串行观察及快照发布，不参与波形收流。
  std::thread observer_worker;
  std::thread operation_worker;
  mutable std::mutex mutex;
  std::condition_variable observer_wake;
  std::condition_variable operation_wake;
  DeviceObservation observation;
  AttributeObservations control_attributes;
  std::optional<Error> control_attribute_error;
  std::chrono::steady_clock::time_point next_control_refresh{};
  std::uint64_t generation = 0;
  std::uint64_t next_operation = 0;
  std::map<std::string, DeviceOperation> operations;
  std::map<std::string, std::string> request_ids;
  std::deque<std::string> pending;
  std::optional<RunningOperation> running;
};

Collector::Collector(CollectionConfig config, WaveformExecutor waveform_executor)
    : config_(std::move(config)), waveform_executor_(std::move(waveform_executor)),
      run_id_(std::to_string(std::random_device{}())) {
  for (std::size_t index = 0; index < config_.sensors.size(); ++index)
    devices_.push_back(std::make_unique<Device>(index));
}

Collector::~Collector() { stop(); }

void Collector::start() {
  if (!stopping_.exchange(false)) return;
  try {
    for (auto &device : devices_) {
      device->observer_worker = std::thread([this, slot = device.get()] { observe_periodically(*slot); });
      device->operation_worker = std::thread([this, slot = device.get()] { run_operations(*slot); });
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
      for (const auto &id : device->pending)
        fail_operation(device->operations.at(id), {"service_stopping", "服务停止，尚未执行触发"});
      device->pending.clear();
    }
    device->observer_wake.notify_one();
    device->operation_wake.notify_one();
  }
  for (auto &device : devices_) {
    if (device->operation_worker.joinable()) device->operation_worker.join();
    if (device->observer_worker.joinable()) device->observer_worker.join();
  }
}

void Collector::collect_once() {
  if (!stopping_) throw std::logic_error("采集已在运行");
  for (auto &device : devices_) {
    refresh(*device);
    refresh_control_attributes(*device);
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

void Collector::run_operations(Device &device) {
  while (!stopping_) {
    DeviceOperation operation;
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
      auto &entry = device.operations.at(device.pending.front());
      device.pending.pop_front();
      device.running = Device::RunningOperation{entry.report.route, entry.request.expected_device_generation, {}};
      entry.state = "running";
      entry.message = "正在执行波形采集";
      operation = entry;
    }
    execute_operation(device, operation);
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
  }
  std::lock_guard<std::mutex> lock(device.mutex);
  const auto &previous = device.observation;
  const bool identity_changed = observation.verified_device_identity != previous.verified_device_identity;
  if (identity_changed) {
    ++device.generation;
    device.control_attributes.clear();
    device.control_attribute_error.reset();
  }
  if (observation.online && (identity_changed || !previous.online)) {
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
        current.batch_observed_at = cached.batch_observed_at;
        current.cleanup_required = cached.cleanup_required;
      }
    }
  }
  device.observation = std::move(observation);
}

// 读真实寄存器的诊断属性与波形任务共用串行执行线程。
void Collector::refresh_control_attributes(Device &device) {
  DeviceMapping mapping;
  std::string identity;
  std::uint64_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(device.mutex);
    if (!device.pending.empty() || !device.observation.online || !device.observation.mapping ||
        device.observation.verified_device_identity.empty()) return;
    mapping = *device.observation.mapping;
    identity = device.observation.verified_device_identity;
    generation = device.generation;
    device.next_control_refresh = std::chrono::steady_clock::now() + control_refresh_interval;
  }
  Result<AttributeObservations> readings;
  try { readings = read_control_attributes(mapping, identity); }
  catch (const std::exception &error) {
    readings.error = Error{"control_observation_failed", error.what()};
  }
  std::lock_guard<std::mutex> lock(device.mutex);
  if (device.generation != generation) return;
  device.control_attribute_error = std::move(readings.error);
  if (readings.data) device.control_attributes = std::move(*readings.data);
}

// The caller holds the device state mutex. Both submit and execute enforce the same request contract.
std::optional<Error> Collector::request_binding_error(const Device &device, const OperationRequest &request) const {
  const auto &sensor = config_.sensors.at(device.index);
  if (request.expected_revision != sensor.revision)
    return Error{"revision_conflict", "配置修订已变化，请重新读取设备状态"};
  if (request.expected_device_generation != device.observation.device_generation)
    return Error{"device_generation_conflict", "设备已断开或重新注册，请重新读取状态"};
  return std::nullopt;
}

std::optional<Error> Collector::readiness_error(const Device &device, DeviceRole route, bool check_submission) const {
  const bool in_progress = check_submission && device.running && device.running->route == route &&
      device.running->generation == device.observation.device_generation;
  const auto error = waveform_readiness_error(device.observation, route, config_.sensors.at(device.index),
                                               config_, in_progress);
  return error || !check_submission ? error : queue_error(device);
}

std::optional<Error> Collector::queue_error(const Device &device) const {
  if (stopping_) return Error{"service_stopping", "服务尚未启动或正在停止"};
  if (device.waiting_for_cleanup()) return Error{"operation_pending_cleanup", "波形任务仍在收尾"};
  if (device.pending.size() + (device.running ? 1u : 0u) >= 2)
    return Error{"device_busy", "该设备已有两项采集任务"};
  if (device.operations.size() >= operation_limit)
    return Error{"operation_budget_exhausted", "设备任务记录已满"};
  return std::nullopt;
}

OperationReply Collector::submit_operation(std::size_t index, const OperationRequest &request) {
  if (index >= devices_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");
  const auto requested_route = validate_waveform_request(request);
  if (!requested_route) return {std::nullopt, requested_route.error,
      requested_route.error->code == "invalid_request" ? OperationDisposition::invalid_request : OperationDisposition::unsupported};
  const auto route = *requested_route.data;
  if (!config_.capture_enabled(route))
    return rejected(OperationDisposition::unsupported, std::string(device_role_name(route)) + "_capture_disabled",
                    "配置尚未启用该路线采集");
  if (!valid_request_id(request.client_request_id) || request.expected_revision.empty() ||
      request.expected_revision.size() > 256 || request.expected_device_generation.empty() ||
      request.expected_device_generation.size() > 128)
    return rejected(OperationDisposition::invalid_request, "invalid_request", "需要有效的请求标识、配置修订和设备代次");

  auto &device = *devices_[index];
  std::lock_guard<std::mutex> lock(device.mutex);
  const auto existing = device.request_ids.find(request.client_request_id);
  if (existing != device.request_ids.end()) {
    const auto &operation = device.operations.at(existing->second);
    const auto &original = operation.request;
    if (original.attribute_key != request.attribute_key || original.requested_value != request.requested_value ||
        original.expected_revision != request.expected_revision ||
        original.expected_device_generation != request.expected_device_generation)
      return rejected(OperationDisposition::conflict, "request_id_conflict", "请求标识已绑定另一份配置或设备代次");
    return {operation, std::nullopt, operation.state == "queued" || operation.state == "running" ?
        OperationDisposition::accepted : OperationDisposition::found};
  }
  if (const auto error = request_binding_error(device, request))
    return {std::nullopt, error, OperationDisposition::conflict};
  if (const auto error = readiness_error(device, route, true)) {
    auto disposition = OperationDisposition::conflict;
    if (error->code == "service_stopping") disposition = OperationDisposition::stopped;
    if (error->code == "operation_budget_exhausted") disposition = OperationDisposition::capacity_exhausted;
    return {std::nullopt, error, disposition};
  }

  DeviceOperation operation;
  operation.id = std::string(device_role_name(route)) + "-" + run_id_ + "-" + std::to_string(index) +
      "-" + std::to_string(++device.next_operation);
  operation.sensor_id = config_.sensors[index].id;
  operation.state = "queued";
  operation.message = "波形采集已排队";
  operation.submitted_at = utc_now();
  operation.request = request;
  operation.report.route = route;
  operation.report.kind = OperationKind::batch_capture;
  device.operations.emplace(operation.id, operation);
  device.request_ids.emplace(request.client_request_id, operation.id);
  device.pending.push_back(operation.id);
  device.operation_wake.notify_one();
  return {operation, std::nullopt, OperationDisposition::accepted};
}

void Collector::execute_operation(Device &device, const DeviceOperation &operation) {
  WaveformCaptureOutcome outcome;
  DeviceMapping mapping;
  std::string identity;
  {
    std::lock_guard<std::mutex> lock(device.mutex);
    outcome.report.error = request_binding_error(device, operation.request);
    if (!outcome.report.error) outcome.report.error = readiness_error(device, operation.report.route, false);
    if (!outcome.report.error) {
      mapping = *device.observation.mapping;
      identity = device.observation.verified_device_identity;
    }
  }
  if (!outcome.report.error && !device_identity_matches(mapping, identity)) {
    outcome.report.error = Error{"device_generation_conflict", "采集前设备身份已变化"};
    refresh(device);
  }
  if (!outcome.report.error) {
    try {
      const auto on_deadline = [&](std::chrono::steady_clock::time_point deadline) {
        std::lock_guard<std::mutex> lock(device.mutex);
        device.running->deadline = deadline;
      };
      outcome = waveform_executor_ ? waveform_executor_(device.index, operation, stopping_, on_deadline) :
          capture_waveform(mapping, operation, stopping_, identity, on_deadline);
      if (!outcome.report.error &&
          (!outcome.batch || (operation.report.route == DeviceRole::raw) !=
              std::holds_alternative<VibrationSamples>(outcome.batch->samples)))
        outcome.report.error = Error{"incomplete_waveform_batch", "执行器未返回该路线的完整波形批次"};
    } catch (const std::exception &error) {
      outcome.report.error = Error{"operation_failed", error.what()};
      outcome.report.cleanup_required = true;
    } catch (...) {
      outcome.report.error = Error{"operation_failed", "波形执行器异常"};
      outcome.report.cleanup_required = true;
    }
    refresh(device);
  }

  std::lock_guard<std::mutex> lock(device.mutex);
  auto &observation = device.observation;
  auto &waveform = observation.waveform(operation.report.route);
  auto &entry = device.operations.at(operation.id);
  const bool same_device = observation.device_generation == operation.request.expected_device_generation;
  if (!same_device && !outcome.report.error)
    outcome.report.error = Error{"device_generation_conflict", "采集期间设备身份变化"};
  outcome.report.route = operation.report.route;
  outcome.report.kind = OperationKind::batch_capture;
  finish_operation(outcome.report);
  entry.report = std::move(outcome.report);
  if (entry.report.succeeded() && outcome.batch) {
    entry.state = "succeeded";
    entry.message = "波形采集已完成";
    entry.batch_id = outcome.batch->id;
    waveform.batch = std::move(outcome.batch);
    waveform.batch_observed_at = std::chrono::steady_clock::now();
  } else {
    entry.state = "failed";
    entry.message = entry.report.error->message;
    if (same_device && entry.report.cleanup_required) waveform.cleanup_required = true;
  }
  device.running.reset();
}

OperationReply Collector::operation(std::size_t index, const std::string &id) const {
  if (index >= devices_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");
  const auto &device = *devices_[index];
  std::lock_guard<std::mutex> lock(device.mutex);
  const auto found = device.operations.find(id);
  if (found == device.operations.end())
    return rejected(OperationDisposition::not_found, "operation_not_found", "该传感器没有此任务");
  auto entry = found->second;
  if (entry.state == "running" && device.waiting_for_cleanup()) entry.message = "波形任务仍在收尾";
  return {std::move(entry), std::nullopt, OperationDisposition::found};
}

DeviceObservation Collector::observation(std::size_t sensor_index) const {
  const auto &device = *devices_.at(sensor_index);
  std::lock_guard<std::mutex> lock(device.mutex);
  auto snapshot = device.observation;
  for (const auto &attribute : device.control_attributes)
    snapshot.properties.insert_or_assign(attribute.first, attribute.second);
  snapshot.control_attribute_error = device.control_attribute_error;
  for (const auto role : waveform_roles) {
    auto &waveform = snapshot.waveform(role);
    const bool running = device.running && device.running->route == role &&
        device.running->generation == snapshot.device_generation;
    waveform.busy = running || std::any_of(device.pending.begin(), device.pending.end(), [&](const auto &id) {
      const auto &queued = device.operations.at(id);
      return queued.report.route == role && queued.request.expected_device_generation == snapshot.device_generation;
    });
    waveform.waiting_cleanup = running && device.waiting_for_cleanup();
    waveform.capture.supported = model_supports_role(config_.sensors.at(sensor_index).model, role);
    waveform.capture.unavailable = readiness_error(device, role, true);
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
    const bool acquiring = device->running && device->running->deadline && snapshot.mapping && snapshot.online &&
        snapshot.device_generation == device->running->generation && !device->waiting_for_cleanup() &&
        config_.capture_enabled(device->running->route) && !snapshot.waveform(device->running->route).cleanup_required;
    if (acquiring) ++result.acquiring_sensors;
    const bool fresh_waveform = std::any_of(waveform_roles.begin(), waveform_roles.end(), [&](DeviceRole role) {
      return config_.capture_enabled(role) && snapshot.has_fresh_waveform(role, config_.stale_after_ms);
    });
    if (snapshot.has_ready_features(config_.stale_after_ms) || acquiring || fresh_waveform) ++result.ready_sensors;
  }
  return result;
}

} // namespace edgesense
