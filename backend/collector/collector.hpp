#pragma once

#include "domain/types.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace edgesense {

// 连接 sensor 与 API：每只传感器一个采集线程，HTTP 只读取缓存副本。
// start/stop/collect_once 由主线程依次调用，不支持并发控制生命周期。
class Collector {
public:
  // explicit 禁止从 Config 隐式转换；构造时只准备缓存，不启动线程。
  explicit Collector(Config config);
  ~Collector(); // 析构时停止并等待线程，避免线程继续访问已销毁对象。
  // 线程和互斥量有唯一所有者，因此禁止复制采集器。
  Collector(const Collector &) = delete;
  Collector &operator=(const Collector &) = delete;
  void start(); // 已运行时直接返回。
  void stop(); // 唤醒并回收全部工作线程，可重复调用。
  void collect_once(); // 仅在线程未运行时同步读一轮，供 --once 使用。
  std::vector<Observation> observations() const; // 加锁复制，调用者使用独立快照。
  const Config &config() const { return config_; }

private:
  void collect(std::size_t index); // 读指定传感器，再替换对应缓存。
  Config config_; // 持有运行期配置，启动后不修改。
  mutable std::mutex mutex_; // 保护停止标志与缓存；mutable 允许 const 方法加锁。
  std::condition_variable wake_; // 停止时提前结束轮询间隔的等待。
  bool stopping_ = true; // 构造后处于未运行状态，访问时受 mutex_ 保护。
  std::vector<Observation> observations_; // 下标与 config_.sensors 一一对应。
  std::vector<std::thread> workers_; // stop 中逐一 join，等待线程结束。
};

} // namespace edgesense
