#pragma once

#include "sensor/sound_capture.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace edgesense {

// 浏览器提交的声音动作；请求标识相同且参数相同，只返回原任务。
struct SoundOperationRequest {
  std::string attribute_key;              // 属性键，目前仅 feature/sensor_sound_capture。
  std::string requested_value;            // 请求写入的文本，目前仅允许 "1"。
  std::string expected_revision;          // 发起动作时看到的配置修订。
  std::string expected_device_generation; // 发起动作时看到的设备代次，防止重连后串用。
  std::string client_request_id;          // 一次用户动作的稳定标识，用于去重。
};

// 任务状态快照；保留请求和执行证据，样本本体放在 Observation::sound_batch。
struct SoundOperation {
  std::string id;               // 服务生成的任务 ID。
  std::string sensor_id;        // 所属传感器的稳定业务 ID。
  std::string attribute_key;    // 此任务操作的属性键。
  std::string requested_value;  // 此任务请求写入的文本。
  std::string state;            // queued/running/succeeded/failed。
  std::string message;          // 当前进度或失败原因，供页面显示。
  std::string submitted_at;     // 受理时间，UTC 文本。
  std::string finished_at;      // 终态时间，未结束时为空。
  SoundOperationRequest request; // 原请求，供重复请求比对和执行前复核。
  std::optional<Error> error;   // 执行失败的结构化原因。
  std::optional<SoundCaptureEvidence> evidence; // 该任务独立的采集和清理证据。
  std::string batch_id;         // 成功批次的 ID，不重复存储样本数组。
  std::chrono::steady_clock::time_point execution_started_at{}; // 执行超时的单调计时起点。
};

// 队列交给 HTTP 层的结果；任务状态 state 与 HTTP 状态码分别保存。
struct OperationReply {
  std::optional<SoundOperation> operation; // 受理或查询成功时的任务副本。
  std::optional<Error> error;              // 请求未被受理或任务不存在的原因。
  int http_status = 202;                  // HTTP 响应码，例如 202、409、404。
};

// 每只设备一条执行线程，最多一项执行、一项等待；回调在队列锁外执行。
class SoundOperations {
public:
  // 执行器执行一次设备动作，返回批次、错误及清理证据。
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
  OperationReply submit(std::size_t sensor_index, const SoundOperationRequest &request);
  // 只在指定传感器的任务表中查询，返回独立副本。
  OperationReply get(std::size_t sensor_index, const std::string &operation_id) const;
  bool busy(std::size_t sensor_index) const; // 有任务执行或等待时返回 true。
  bool cleanup_required(std::size_t sensor_index) const; // 清理未确认时禁止后续触发。
  // 超过期限但执行器尚未返回，仍须等待内核触发和收尾。
  bool waiting_for_cleanup(std::size_t sensor_index,
      std::chrono::milliseconds deadline = std::chrono::seconds{45}) const;
  void reset_cleanup_state(std::size_t sensor_index); // 设备身份改变时清除旧实例的清理标记。

private:
  // 一只设备的等待队列、任务记录和请求去重索引，均受 mutex_ 保护。
  struct DeviceQueue {
    std::deque<std::string> pending_operation_ids; // 按受理顺序等待执行的任务 ID。
    std::map<std::string, SoundOperation> operations_by_id; // 任务 ID → 完整任务记录。
    std::map<std::string, std::string> operation_ids_by_request_id; // 客户端请求 ID → 任务 ID。
    bool has_running_operation = false; // 当前是否已有执行中的任务。
    bool cleanup_required = false;     // 上一动作的 Buffer 清理是否需要处理。
    std::chrono::steady_clock::time_point execution_started_at{}; // 当前动作的超时基准。
  };
  // 调用方持有 mutex_；找到相同请求时返回原任务，参数不同时返回冲突。
  OperationReply find_existing_request(std::size_t sensor_index, const SoundOperationRequest &request) const;
  void run_device_queue(std::size_t sensor_index); // 等待、取出并串行执行该设备的任务。
  std::vector<SensorConfig> sensors_; // 固定配置副本，下标与 device_queues_ 一致。
  Executor executor_;                // Collector 提供的设备执行回调。
  Validator validator_;              // Collector 提供的状态校验回调。
  mutable std::mutex mutex_;          // 保护队列、任务记录和序号，允许 const 查询加锁。
  std::condition_variable wake_;      // 新任务或停止请求到来时唤醒任务线程。
  std::vector<DeviceQueue> device_queues_; // 每只配置设备一份队列状态。
  std::vector<std::thread> workers_;   // 每只设备的任务线程，停止时全部 join。
  std::atomic<bool> stop_requested_{true}; // 初始未运行；true 时拒绝新任务并退出线程。
  std::string run_id_;                // 本次服务运行的随机标识，用于构造唯一任务 ID。
  std::uint64_t next_operation_number_ = 0; // 本次运行内递增的任务序号。
};

} // namespace edgesense
