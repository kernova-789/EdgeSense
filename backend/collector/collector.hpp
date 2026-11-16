#pragma once

#include "domain/observation.hpp"
#include "sensor/iio/attribute_reader.hpp"
#include "collector/sound_operations.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace edgesense {

// 连接 sensor 与 API：每只传感器一个采集线程，HTTP 只读取缓存副本。
// start/stop/collect_once 由主线程依次调用，不支持并发控制生命周期。
class Collector {
public:
  // explicit 禁止从 Config 隐式转换；构造时只准备缓存，不启动线程。
  explicit Collector(Config config, SoundOperations::Executor sound_executor = {});
  ~Collector(); // 析构时停止并等待线程，避免线程继续访问已销毁对象。
  // 线程和互斥量有唯一所有者，因此禁止复制采集器。
  Collector(const Collector &) = delete;
  Collector &operator=(const Collector &) = delete;
  void start(); // 已运行时直接返回。
  void stop(); // 唤醒并回收全部工作线程，可重复调用。
  void collect_once(); // 仅在线程未运行时同步读一轮，供 --once 使用。
  std::vector<DeviceObservation> observations() const; // 加锁复制，调用者使用独立快照。
  const Config &config() const { return config_; } // 返回生命周期内不变的配置引用。
  // HTTP 入口只提交请求，实际设备动作交给声音任务线程。
  OperationReply submit_sound(std::size_t index, const SoundOperationRequest &request);
  // 查询指定设备的任务副本，不执行硬件访问。
  // operation_id 采用任务响应的 id，例如 "sound-1a2b3c4d-1"，不使用批次或客户端请求 ID。
  OperationReply sound_operation(std::size_t index, const std::string &operation_id) const;

private:
  void collect(std::size_t index); // 读指定传感器，再替换对应缓存。
  void collect_locked(std::size_t index, std::optional<DeviceRole> route = std::nullopt); // 调用方持有该设备 I/O 锁。
  // 检查开关、修订、设备代次和当前缓存状态。
  std::optional<Error> validate_sound(std::size_t index, const SoundOperationRequest &request) const;
  // 持设备 I/O 锁执行一次声音会话，复核身份后发布不可变批次。
  // operation_id 由队列传入，例 "sound-1a2b3c4d-1"；原样绑定本次批次，不在执行器中重新生成。
  SoundCaptureOutcome execute_sound(std::size_t index, const SoundOperationRequest &request,
      const std::string &operation_id, const std::atomic<bool> &stopping);
  Config config_; // 持有运行期配置，启动后不修改。
  mutable std::mutex mutex_; // 保护运行标志与缓存；mutable 允许 const 方法加锁。
  std::condition_variable wake_; // 停止时提前结束轮询间隔的等待。
  bool running_ = false; // true 允许运行，false 未启动或已请求停止；访问时受 mutex_ 保护。
  std::vector<DeviceObservation> observations_; // 下标与 config_.sensors 一一对应。
  std::vector<AttributeCache> attribute_caches_; // 每设备的静态/慢速缓存，访问时持对应 I/O 锁。
  std::vector<std::unique_ptr<std::mutex>> device_io_mutexes_; // 串行观察与声音任务中的慢速设备操作。
  std::vector<std::string> device_fingerprints_; // 每项为 AttributeCache::device_fingerprint，多行格式例 "父路径\nxyzs\ncfg-9ab7d2\n角色路径:设备号:inode"；未发现设备为空。
  std::vector<std::uint64_t> generation_counters_; // 每设备身份变化次数，用于生成业务代次。
  std::string run_id_; // random_device 结果转十进制文本，例 "314159265"；自动用于 deviceGeneration，重启会重新生成，不手填。
  SoundOperations::Executor sound_executor_; // 可选测试执行器；为空时采用真实 IIO 实现。
  SoundOperations sound_operations_; // 每设备声音队列、任务记录及执行线程。
  std::vector<std::thread> workers_; // stop 中逐一 join，等待线程结束。
};

} // namespace edgesense
