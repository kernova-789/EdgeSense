#include "collector.hpp"

#include "sensor/sensor.hpp"
#include <stdexcept>

namespace edgesense {

// 初始化列表先接收配置，再按传感器数量创建缓存。
Collector::Collector(Config config)
    : config_(std::move(config)), observations_(config_.sensors.size()) {
  for (auto &observation : observations_) {
    observation.received_at = utc_now();
    observation.error = Error{"initializing", "等待首次设备发现和有效采样"};
  }
}

Collector::~Collector() { stop(); }

void Collector::collect(std::size_t index) {
  Observation observation;
  try {
    // 文件读取可能较慢，放在锁外，避免阻塞其他传感器和 HTTP 缓存读取。
    observation = observe_sensor(config_.iio_root, config_.sensors.at(index), config_.stale_after_ms);
  } catch (const std::exception &error) {
    // 单只设备异常变成该项错误，不中断其他采集线程。
    observation.error = Error{"collector_failed", error.what()};
    observation.received_at = utc_now();
    observation.age_observed_at = std::chrono::steady_clock::now();
  }
  // lock_guard 构造时加锁，离开作用域自动解锁，只保护缓存替换。
  std::lock_guard<std::mutex> lock(mutex_);
  observations_.at(index) = std::move(observation);
}

void Collector::collect_once() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopping_) throw std::logic_error("采集已在运行，不能并发 collect_once");
  }
  // 此模式按顺序读取；每项仍通过同一个 collect 更新缓存。
  for (std::size_t i = 0; i < config_.sensors.size(); ++i) collect(i);
}

void Collector::start() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopping_) return;
    stopping_ = false;
  }
  try {
    for (std::size_t i = 0; i < config_.sensors.size(); ++i) {
      // this 访问当前对象；i 按值捕获，避免线程引用循环中继续变化的下标。
      workers_.emplace_back([this, i] {
        for (;;) {
          {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) return;
          }
          collect(i);
          std::unique_lock<std::mutex> lock(mutex_);
          // wait_for 等待时释放锁，返回前重新加锁；谓词处理通知和虚假唤醒。
          // 返回 true 表示收到停止请求，否则超时后开始下一轮。
          if (wake_.wait_for(lock, std::chrono::milliseconds(config_.poll_interval_ms),
                             [this] { return stopping_; })) return;
        }
      });
    }
  } catch (...) {
    // 部分线程创建成功后仍可能抛异常，先回收它们，再原样向上传递异常。
    stop();
    throw;
  }
}

void Collector::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  // 解锁后通知和 join，否则线程退出时可能因等待同一把锁而卡住。
  // 正在进行的设备读取仍需返回，notify_all 只唤醒间隔等待。
  wake_.notify_all();
  for (auto &worker : workers_) if (worker.joinable()) worker.join();
  workers_.clear();
}

std::vector<Observation> Collector::observations() const {
  std::lock_guard<std::mutex> lock(mutex_);
  // 返回副本而非内部引用，JSON 序列化不必一直占用采集锁。
  return observations_;
}

} // namespace edgesense
