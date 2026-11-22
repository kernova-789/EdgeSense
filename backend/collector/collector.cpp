#include "common/time.hpp"
#include "collector/collector.hpp"
#include "sensor/sound/capture.hpp"
#include "collector/sound_policy.hpp"
#include "sensor/sound/state.hpp"
#include "sensor/models/attributes.hpp"

#include "sensor/sensor.hpp"
#include <stdexcept>
#include <random>

namespace edgesense {

// 初始化列表先接收配置，再按传感器数量创建缓存。
Collector::Collector(Config config, SoundOperations::Executor sound_executor)
    : config_(std::move(config)), observations_(config_.sensors.size()),
      attribute_caches_(config_.sensors.size()),
      device_generation_numbers_(config_.sensors.size()), run_id_(std::to_string(std::random_device{}())),
      sound_executor_(std::move(sound_executor)),
      sound_operations_(config_.sensors,
          [this](auto sensor_index, const auto &request, const auto &id, const auto &stopping) {
            return execute_sound(sensor_index, request, id, stopping);
          }, [this](auto sensor_index, const auto &request) { return validate_sound(sensor_index, request); }) {
  for (std::size_t i = 0; i < config_.sensors.size(); ++i) {
    device_io_mutexes_.push_back(std::make_unique<std::mutex>());
    auto &observation = observations_[i];
    observation.received_at = utc_now();
    observation.error = Error{"initializing", "等待首次设备发现和有效采样"};
  }
}

// 析构前完成任务和采集线程的停止与回收。
Collector::~Collector() { stop(); }

// 先取得该设备 I/O 锁，防止观察与声音设置/触发相互穿插。
void Collector::collect(std::size_t sensor_index) {
  std::lock_guard<std::mutex> device_lock(*device_io_mutexes_.at(sensor_index));
  refresh_observation_locked(sensor_index);
}

// 完成一轮状态观察，更新设备代次并替换发布缓存。
void Collector::refresh_observation_locked(std::size_t sensor_index, std::optional<DeviceRole> route) {
  DeviceObservation observation;
  try {
    // 文件读取可能较慢，放在锁外，避免阻塞其他传感器和 HTTP 缓存读取。
    observation = observe_sensor(config_.iio_root, config_.sensors.at(sensor_index), config_.stale_after_ms,
                                 &attribute_caches_.at(sensor_index), std::chrono::steady_clock::now(), route);
  } catch (const std::exception &error) {
    // 单只设备异常变成该项错误，不中断其他采集线程。
    observation.error = Error{"collector_failed", error.what()};
    observation.received_at = utc_now();
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const auto &previous = observations_.at(sensor_index);
  const bool identity_changed = observation.verified_device_identity != previous.verified_device_identity;
  if (identity_changed) {
    ++device_generation_numbers_.at(sensor_index);
    sound_operations_.on_device_identity_changed(sensor_index);
  }
  if (!observation.verified_device_identity.empty())
    observation.device_generation = "device-" + run_id_ + "-" + std::to_string(sensor_index) + "-" +
        std::to_string(device_generation_numbers_.at(sensor_index));
  if (!identity_changed && !observation.device_generation.empty()) {
    observation.sound.batch = previous.sound.batch;
    observation.sound.batch_observed_at = previous.sound.batch_observed_at;
    if (route) {
      if (*route != DeviceRole::feature) observation.feature = previous.feature;
      if (*route != DeviceRole::sound) observation.sound = previous.sound;
      for (const auto &entry : previous.properties)
        observation.properties.emplace(entry.first, entry.second);
    }
  }
  observations_.at(sensor_index) = std::move(observation);
}

// 仅检查配置和内存中的最新设备状态，不在请求线程读写硬件。
std::optional<Error> Collector::validate_sound(std::size_t sensor_index, const SoundOperationRequest &request) const {
  if (!config_.enable_sound_capture) return Error{"sound_capture_disabled", "配置尚未启用声音采集"};
  if (request.expected_revision != config_.sensors.at(sensor_index).revision)
    return Error{"revision_conflict", "配置修订已变化，请重新读取设备状态"};
  std::lock_guard<std::mutex> lock(mutex_);
  if (sound_operations_.status(sensor_index).cleanup_required)
    return Error{"cleanup_required", "声音 Buffer 清理未确认，需要先处理设备状态"};
  const auto &observation = observations_.at(sensor_index);
  if (!model_supports_role(config_.sensors.at(sensor_index).model, DeviceRole::sound))
    return Error{"model_not_supported", "当前型号不支持声音采集"};
  if (request.expected_device_generation != observation.device_generation)
    return Error{"device_generation_conflict", "设备已断开或重新注册，请重新读取状态"};
  return sound_device_error(observation);
}

// 在设备 I/O 锁内复核身份、执行采集并发布经过确认的批次。
// operation_id 为队列提供的任务 ID，如 "sound-1a2b3c4d-1"；绑定新批次并用于发布后查询。
SoundCaptureOutcome Collector::execute_sound(std::size_t sensor_index, const SoundOperationRequest &request,
    const std::string &operation_id, const std::atomic<bool> &stopping) {
  std::lock_guard<std::mutex> device_lock(*device_io_mutexes_.at(sensor_index));
  SoundCaptureOutcome outcome;
  if (stopping) { outcome.report.error = Error{"service_stopping", "服务停止，未执行触发"}; return outcome; }
  // 在真正执行前重新发现和校验，排队期间的重连不能把任务移交给新实例。
  refresh_observation_locked(sensor_index, DeviceRole::sound);
  if (const auto error = validate_sound(sensor_index, request)) { outcome.report.error = error; return outcome; }
  DeviceMapping mapping;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    mapping = *observations_.at(sensor_index).mapping;
  }
  outcome = sound_executor_ ? sound_executor_(sensor_index, request, operation_id, stopping) :
      capture_sound(mapping, request.expected_revision, request.expected_device_generation, operation_id, stopping);
  // 任务可能建立了声音固定布局，下一轮重新读取元数据缓存。
  attribute_caches_.at(sensor_index).clear_values();
  refresh_observation_locked(sensor_index, DeviceRole::sound);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto &observation = observations_.at(sensor_index);
    if (observation.device_generation != request.expected_device_generation) {
      outcome.batch.reset();
      if (!outcome.report.error) outcome.report.error = Error{"device_generation_conflict", "采集期间设备身份变化，未发布声音批次"};
      finish_operation(outcome.report);
    }
    if (outcome.report.succeeded() && outcome.batch) {
      observation.sound.batch = outcome.batch;
      observation.sound.batch_observed_at = std::chrono::steady_clock::now();
    }
  }
  return outcome;
}

// 将 HTTP 请求转交声音队列，立即返回受理或拒绝结果。
SoundOperationReply Collector::submit_sound(std::size_t sensor_index, const SoundOperationRequest &request) {
  return sound_operations_.submit(sensor_index, request);
}
// 返回指定设备的任务快照。
// id 是 submit_sound 返回的任务 ID，如 "sound-1a2b3c4d-1"，不是客户端请求 ID 或批次 ID。
SoundOperationReply Collector::sound_operation(std::size_t sensor_index, const std::string &id) const {
  return sound_operations_.get(sensor_index, id);
}

// 未启动线程时同步观察所有配置设备，供命令行 --once 使用。
void Collector::collect_once() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_) throw std::logic_error("采集已在运行，不能并发 collect_once");
  }
  // 此模式按顺序读取；每项仍通过同一个 collect 更新缓存。
  for (std::size_t i = 0; i < config_.sensors.size(); ++i) collect(i);
}

// 启动可选声音队列和每设备观察线程，重复启动不创建额外线程。
void Collector::start() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_) return;
    running_ = true;
  }
  try {
    if (config_.enable_sound_capture) sound_operations_.start();
    for (std::size_t i = 0; i < config_.sensors.size(); ++i) {
      // this 访问当前对象；i 按值捕获，避免线程引用循环中继续变化的下标。
      workers_.emplace_back([this, i] {
        for (;;) {
          {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!running_) return;
          }
          collect(i);
          std::unique_lock<std::mutex> lock(mutex_);
          // wait_for 等待时释放锁，返回前重新加锁；谓词处理通知和虚假唤醒。
          // 返回 true 表示收到停止请求，否则超时后开始下一轮。
          if (wake_.wait_for(lock, std::chrono::milliseconds(config_.poll_interval_ms),
                             [this] { return !running_; })) return;
        }
      });
    }
  } catch (...) {
    // 部分线程创建成功后仍可能抛异常，先回收它们，再原样向上传递异常。
    stop();
    throw;
  }
}

// 先请求停止，再等待在途声音收尾和所有观察线程退出。
void Collector::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  // 解锁后通知和 join，否则线程退出时可能因等待同一把锁而卡住。
  // 正在进行的设备读取仍需返回，notify_all 只唤醒间隔等待。
  wake_.notify_all();
  // 在途触发必须与收流、清理一起结束，不能先销毁采集上下文。
  sound_operations_.stop();
  for (auto &worker : workers_) if (worker.joinable()) worker.join();
  workers_.clear();
}

// 复制发布缓存后附上队列状态，HTTP 序列化不占用设备 I/O 锁。
std::vector<DeviceObservation> Collector::observations() const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto result = observations_;
  for (std::size_t sensor_index = 0; sensor_index < result.size(); ++sensor_index) {
    const auto queue = sound_operations_.status(sensor_index);
    auto &sound = result[sensor_index].sound;
    sound.busy = queue.busy;
    sound.cleanup_required = queue.cleanup_required;
    sound.waiting_cleanup = queue.waiting_cleanup;
  }
  return result;
}

std::optional<Error> sound_device_error(const DeviceObservation &device) {
  if (!device.mapping || device.mapping->sound_path.empty())
    return Error{"device_missing", "尚未发现声音 IIO 设备"};
  return sound_capture_precondition(device.online, device.sound, device.properties, device.acquisition);
}

std::optional<Error> sound_start_error(const DeviceObservation &device, const Config &config, bool model_supports_sound) {
  if (!model_supports_sound) return Error{"model_not_supported", "当前型号不支持声音采集"};
  if (!config.enable_sound_capture) return Error{"sound_capture_disabled", "配置尚未启用声音采集"};
  if (device.sound.cleanup_required) return Error{"cleanup_required", "声音 Buffer 清理未确认"};
  if (device.sound.waiting_cleanup) return Error{"operation_pending_cleanup", "声音任务仍在收尾"};
  if (device.sound.busy) return Error{"device_busy", "声音任务已受理"};
  return sound_device_error(device);
}

} // namespace edgesense
