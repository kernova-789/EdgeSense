#include "common/time.hpp"
#include "collector/sound_operations.hpp"

#include <algorithm>
#include <random>
#include <sstream>

namespace edgesense {
namespace {
constexpr std::size_t maximum_operations = 1024;
// 组装请求被拒绝时的 HTTP 状态码和业务错误。
// code/message 如 "device_busy" / "该设备已有一项执行和一项等待任务"；前者给程序判断，后者供人阅读。
SoundOperationReply rejected(OperationDisposition disposition, const std::string &code, const std::string &message) {
  return {std::nullopt, Error{code, message}, disposition};
}
// 同一请求标识只能对应完全相同的目标、写入值、修订和设备代次。
bool same_request(const SoundOperationRequest &left, const SoundOperationRequest &right) {
  return left.attribute_key == right.attribute_key && left.requested_value == right.requested_value &&
      left.expected_revision == right.expected_revision &&
      left.expected_device_generation == right.expected_device_generation;
}
// 限制请求标识长度和字符集，便于可靠去重和查询。
// id 是客户端动作去重标识，如 "capture-20261116-001"；允许 1～128 字节 ASCII 字母/数字和 -_.:。
bool valid_request_id(const std::string &id) {
  return !id.empty() && id.size() <= 128 && std::all_of(id.begin(), id.end(), [](unsigned char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == ':';
  });
}
} // namespace

// 保存设备、执行/校验回调，并生成本次运行的任务 ID 前缀。
SoundOperations::SoundOperations(const std::vector<SensorConfig> &sensors, Executor executor, Validator validator)
    : sensors_(sensors), executor_(std::move(executor)), validator_(std::move(validator)),
      device_queues_(sensors.size()) {
  std::random_device random;
  std::ostringstream id;
  id << std::hex << random() << random() << random() << random();
  run_id_ = id.str();
}
// 析构前确保在途任务和线程都已退出。
SoundOperations::~SoundOperations() { stop(); }

// 生命周期调用由外部串行控制；已经运行时不重复创建线程。
void SoundOperations::start() {
  if (!stop_requested_.exchange(false)) return;
  try {
    for (std::size_t sensor_index = 0; sensor_index < device_queues_.size(); ++sensor_index)
      workers_.emplace_back([this, sensor_index] { run_device_queue(sensor_index); });
  } catch (...) { stop(); throw; }
}

// 等待队列直接失败，在途任务继续受控收尾并 join。
void SoundOperations::stop() {
  stop_requested_ = true;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto &device : device_queues_) {
      for (const auto &id : device.pending_operation_ids) {
        auto &operation = device.operations_by_id.at(id);
        operation.state = "failed";
        operation.report.error = Error{"service_stopping", "服务停止，尚未执行声音触发"};
        operation.message = operation.report.error->message;
        finish_operation(operation.report);
      }
      device.pending_operation_ids.clear();
    }
  }
  wake_.notify_all();
  for (auto &worker : workers_) if (worker.joinable()) worker.join();
  workers_.clear();
}

// 调用方持队列锁；返回原任务、参数冲突，或表示新请求的空结果。
SoundOperationReply SoundOperations::find_existing_request(std::size_t sensor_index, const SoundOperationRequest &request) const {
  const auto &device = device_queues_.at(sensor_index);
  const auto found = device.operation_ids_by_request_id.find(request.client_request_id);
  if (found == device.operation_ids_by_request_id.end()) return {};
  const auto &operation = device.operations_by_id.at(found->second);
  if (!same_request(operation.request, request))
    return rejected(OperationDisposition::conflict, "request_id_conflict", "同一请求标识已用于不同的采集参数");
  return {operation, std::nullopt, operation.state == "queued" || operation.state == "running" ? OperationDisposition::accepted : OperationDisposition::found};
}

// 去重优先于当前设备校验，掉线后仍可找回已受理任务。
SoundOperationReply SoundOperations::submit(std::size_t sensor_index, const SoundOperationRequest &request) {
  if (sensor_index >= device_queues_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");
  if (request.attribute_key != "feature/sensor_sound_capture" || request.requested_value != "1")
    return rejected(OperationDisposition::unsupported, "operation_not_implemented", "仅开放声音单批采集，其他写入尚未实现");
  if (!valid_request_id(request.client_request_id) || request.expected_revision.empty() ||
      request.expected_revision.size() > 256 || request.expected_device_generation.empty() ||
      request.expected_device_generation.size() > 128)
    return rejected(OperationDisposition::invalid_request, "invalid_request", "需要有效的请求标识、配置修订和设备代次");
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto previous = find_existing_request(sensor_index, request);
    if (previous.operation || previous.error) return previous;
  }
  // 重复请求先返回原任务；设备随后掉线也不会触发重发。
  if (validator_) if (const auto error = validator_(sensor_index, request))
    return {std::nullopt, error, error->code == "sound_capture_disabled" ? OperationDisposition::unsupported : OperationDisposition::conflict};
  std::lock_guard<std::mutex> lock(mutex_);
  const auto previous = find_existing_request(sensor_index, request);
  if (previous.operation || previous.error) return previous;
  if (stop_requested_) return rejected(OperationDisposition::stopped, "service_stopping", "服务尚未启动或正在停止");
  auto &device = device_queues_.at(sensor_index);
  if (device.cleanup_required) return rejected(OperationDisposition::conflict, "cleanup_required", "声音 Buffer 清理未确认，需要先处理设备状态");
  if (device.has_running_operation && std::chrono::steady_clock::now() - device.execution_started_at > std::chrono::seconds{45})
    return rejected(OperationDisposition::conflict, "operation_pending_cleanup", "声音任务超时，仍在等待内核返回和Buffer 清理，未重发触发");
  if (device.pending_operation_ids.size() + (device.has_running_operation ? 1U : 0U) >= 2)
    return rejected(OperationDisposition::conflict, "device_busy", "该设备已有一项执行和一项等待任务");
  // 不淘汰幂等记录后重发触发；达到预算后明确拒绝新动作。
  if (device.operations_by_id.size() >= maximum_operations)
    return rejected(OperationDisposition::capacity_exhausted, "operation_budget_exhausted", "本服务运行期的设备任务记录已满，请导出证据并重启服务");
  SoundOperation operation;
  operation.id = "sound-" + run_id_ + "-" + std::to_string(++next_operation_number_);
  operation.sensor_id = sensors_.at(sensor_index).id;
  operation.state = "queued";
  operation.report.route = DeviceRole::sound;
  operation.report.kind = OperationKind::batch_capture;
  operation.message = "声音采集已排队";
  operation.submitted_at = utc_now();
  operation.request = request;
  device.operation_ids_by_request_id.emplace(request.client_request_id, operation.id);
  device.operations_by_id.emplace(operation.id, operation);
  device.pending_operation_ids.push_back(operation.id);
  wake_.notify_all();
  return {operation, std::nullopt, OperationDisposition::accepted};
}

// 复制指定传感器的任务，并补充超时收尾提示。
// id 填本队列返回的任务 ID，如 "sound-1a2b3c4d-1"；不能把 client_request_id 当查询 ID。
SoundOperationReply SoundOperations::get(std::size_t sensor_index, const std::string &id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (sensor_index >= device_queues_.size()) return rejected(OperationDisposition::not_found, "sensor_not_found", "传感器不存在");
  const auto &operations_by_id = device_queues_.at(sensor_index).operations_by_id;
  const auto found = operations_by_id.find(id);
  if (found == operations_by_id.end()) return rejected(OperationDisposition::not_found, "operation_not_found", "该传感器没有此任务，服务重启后不会自动重发");
  auto operation = found->second;
  if (operation.state == "running" &&
      std::chrono::steady_clock::now() - operation.execution_started_at > std::chrono::seconds{45})
    operation.message = "声音任务已超时，仍在等待内核触发返回、收流和清理；请勿重发采集";
  return {operation, std::nullopt, OperationDisposition::found};
}
SoundQueueStatus SoundOperations::status(std::size_t sensor_index) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto &queue = device_queues_.at(sensor_index);
  const bool waiting_cleanup = queue.has_running_operation &&
      std::chrono::steady_clock::now() - queue.execution_started_at > std::chrono::seconds{45};
  return {queue.has_running_operation || !queue.pending_operation_ids.empty(),
          waiting_cleanup, queue.cleanup_required};
}
// 新设备身份不继承旧实例的清理标志。
void SoundOperations::on_device_identity_changed(std::size_t sensor_index) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto &device = device_queues_.at(sensor_index);
  ++device.identity_epoch;
  device.cleanup_required = false;
}

// 每设备的任务循环；执行回调时释放队列锁，其他设备和查询可继续。
void SoundOperations::run_device_queue(std::size_t sensor_index) {
  for (;;) {
    SoundOperation operation;
    std::uint64_t execution_epoch;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [&] { return stop_requested_ || !device_queues_.at(sensor_index).pending_operation_ids.empty(); });
      if (stop_requested_) return;
      auto &device = device_queues_.at(sensor_index);
      operation = device.operations_by_id.at(device.pending_operation_ids.front());
      device.pending_operation_ids.pop_front();
      if (device.cleanup_required) {
        auto &blocked = device.operations_by_id.at(operation.id);
        blocked.state = "failed";
        blocked.report.error = Error{"cleanup_required", "前一任务的声音 Buffer 清理未确认，未执行本次触发"};
        blocked.message = blocked.report.error->message;
        finish_operation(blocked.report);
        continue;
      }
      execution_epoch = device.identity_epoch;
      device.has_running_operation = true;
      device.execution_started_at = std::chrono::steady_clock::now();
      device.operations_by_id.at(operation.id).state = "running";
      device.operations_by_id.at(operation.id).execution_started_at = device.execution_started_at;
      device.operations_by_id.at(operation.id).message = "声音采集中，正在并行接收 IIO 数据";
    }
    SoundCaptureOutcome outcome;
    const auto started_at = utc_now();
    bool executing = false;
    try {
      if (validator_) outcome.report.error = validator_(sensor_index, operation.request);
      if (!outcome.report.error) { executing = true; outcome = executor_(sensor_index, operation.request, operation.id, stop_requested_); }
    } catch (const std::exception &error) {
      outcome.report.error = Error{"operation_failed", error.what()};
      outcome.report.cleanup_required = executing;
    } catch (...) {
      outcome.report.error = Error{"operation_failed", "声音执行器异常，设备状态需要确认"};
      outcome.report.cleanup_required = executing;
    }
    outcome.report.route = DeviceRole::sound;
    outcome.report.kind = OperationKind::batch_capture;
    if (outcome.report.started_at.empty()) outcome.report.started_at = started_at;
    if (!outcome.report.error && !outcome.batch)
      outcome.report.error = Error{"incomplete_sound_batch", "执行器未返回经过确认的完整批次"};
    finish_operation(outcome.report);
    std::lock_guard<std::mutex> lock(mutex_);
    auto &device = device_queues_.at(sensor_index);
    auto &stored = device.operations_by_id.at(operation.id);
    stored.state = outcome.report.succeeded() && outcome.batch ? "succeeded" : "failed";
    stored.report = std::move(outcome.report);
    if (stored.state == "failed" && !stored.report.error)
      stored.report.error = Error{"incomplete_sound_batch", "执行器未返回经过确认的完整声音批次"};
    stored.message = stored.report.error ? stored.report.error->message : "声音采集、完整性校验和Buffer 清理均已完成";
    if (stored.state == "succeeded" && outcome.batch) stored.batch_id = outcome.batch->id;
    if (device.identity_epoch == execution_epoch && stored.report.cleanup_required)
      device.cleanup_required = true;
    device.has_running_operation = false;
  }
}

} // namespace edgesense
