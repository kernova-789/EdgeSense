#pragma once

#include "domain/sound.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace edgesense {

enum class OperationDisposition {
  found, accepted, invalid_request, not_found, conflict, capacity_exhausted, unsupported, stopped
};

struct SoundOperationReply {
  std::optional<SoundOperation> operation;
  std::optional<Error> error;
  OperationDisposition disposition = OperationDisposition::accepted;
};

struct SoundQueueStatus {
  bool busy;
  bool waiting_cleanup;
  bool cleanup_required;
};

// 每只设备一条执行线程，最多一项执行、一项等待；回调在队列锁外执行。
class SoundOperations {
public:
  // 执行器执行一次设备动作，返回批次、错误及清理证据。
  // 回调中的 std::string 参数为队列生成的 operation_id，例 "sound-1a2b3c4d-1"；不是 client_request_id。
  using Executor = std::function<SoundCaptureOutcome(std::size_t, const SoundOperationRequest &,
      const std::string &, const std::atomic<bool> &)>;
  // 校验器在入队和实际执行前检查修订、设备代次等条件。
  using Validator = std::function<std::optional<Error>(std::size_t, const SoundOperationRequest &)>;
  // 保存设备和回调；线程到 start() 才启动。
  SoundOperations(const std::vector<SensorConfig> &sensors, Executor executor, Validator validator);
  ~SoundOperations(); // 停止并等待线程，保证回调不再访问外部对象。
  void start();       // 为每只配置设备启动一个任务线程，可重复调用。
  void stop();        // 拒绝新动作、取消等待任务，等待在途采集及清理结束。
  // 检查请求、查找重复任务，再将新动作放入有界队列。
  SoundOperationReply submit(std::size_t sensor_index, const SoundOperationRequest &request);
  // 只在指定传感器的任务表中查询，返回独立副本。
  // operation_id 填 submit 返回的 id，例 "sound-1a2b3c4d-1"；不要填批次 ID（末尾带 -sound）。
  SoundOperationReply get(std::size_t sensor_index, const std::string &operation_id) const;
  SoundQueueStatus status(std::size_t sensor_index) const;
  void on_device_identity_changed(std::size_t sensor_index); // 设备身份改变时清除旧实例的清理标记。

private:
  // 一只设备的等待队列、任务记录和请求去重索引，均受 mutex_ 保护。
  struct DeviceQueue {
    std::deque<std::string> pending_operation_ids; // 等待中的任务 ID，如 {"sound-1a2b3c4d-2"}；不放客户端去重 ID。
    std::map<std::string, SoundOperation> operations_by_id; // 键为任务 ID，如 "sound-1a2b3c4d-1"；值为该任务的完整状态。
    std::map<std::string, std::string> operation_ids_by_request_id; // 客户端去重 ID → 任务 ID，例 {"capture-20261116-001", "sound-1a2b3c4d-1"}。
    std::uint64_t identity_epoch = 0; // 更换设备后忽略旧任务的清理标记。
    bool has_running_operation = false; // 当前是否已有执行中的任务。
    bool cleanup_required = false;     // 上一动作的 Buffer 清理是否需要处理。
    std::chrono::steady_clock::time_point execution_started_at{}; // 当前动作的超时基准。
  };
  // 调用方持有 mutex_；找到相同请求时返回原任务，参数不同时返回冲突。
  SoundOperationReply find_existing_request(std::size_t sensor_index, const SoundOperationRequest &request) const;
  void run_device_queue(std::size_t sensor_index); // 等待、取出并串行执行该设备的任务。
  std::vector<SensorConfig> sensors_; // 固定配置副本，下标与 device_queues_ 一致。
  Executor executor_;                // Collector 提供的设备执行回调。
  Validator validator_;              // Collector 提供的状态校验回调。
  mutable std::mutex mutex_;          // 保护队列、任务记录和序号，允许 const 查询加锁。
  std::condition_variable wake_;      // 新任务或停止请求到来时唤醒任务线程。
  std::vector<DeviceQueue> device_queues_; // 每只配置设备一份队列状态。
  std::vector<std::thread> workers_;   // 每只设备的任务线程，停止时全部 join。
  std::atomic<bool> stop_requested_{true}; // 初始未运行；true 时拒绝新任务并退出线程。
  std::string run_id_; // random_device 生成的十六进制文本，如 "1a2b3c4d"（示意），自动拼入任务 ID；外部不解析或手填。
  std::uint64_t next_operation_number_ = 0; // 本次运行内递增的任务序号。
};

} // namespace edgesense
