#pragma once

#include "sensor/sound/capture.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace edgesense {

// 浏览器提交的声音动作；请求标识相同且参数相同，只返回原任务。
struct SoundOperationRequest {
  std::string attribute_key; // 请求填写完整属性键，目前只允许 "feature/sensor_sound_capture"；不是 sysfs 绝对路径。
  std::string requested_value; // 请求填写触发文本，目前只允许 "1"；不是 "true"，也不支持用 "0" 取消正在执行的同步触发。
  std::string expected_revision; // 请求复制最新遥测 revision；例 "cfg-9ab7d2"，不能自行递增；用来拒绝过期配置请求。
  std::string expected_device_generation; // 请求复制最新 deviceGeneration；例 "device-314159265-0-1"；重连后须重新取得。
  std::string client_request_id; // 调用方为一次动作生成，如 "capture-20261116-001"；1～128 字节，仅 ASCII 字母/数字及 -_.:；重试同一动作复用它。
};

// 任务状态快照；保留请求和执行证据，样本本体放在 DeviceObservation::sound.batch。
struct SoundOperation {
  std::string id; // 队列自动生成：sound-十六进制运行号-序号，例 "sound-1a2b3c4d-1"；用此 ID 查询任务。
  std::string sensor_id; // 从配置复制稳定设备 ID，例 "sensor-1"；不是 IIO 编号或 serial0-0 父设备名。
  std::string state; // 队列设置的状态，仅 "queued"/"running"/"succeeded"/"failed"；例 "running"，不由调用方写入。
  std::string message; // 队列生成的可读进度/错误说明，例 "声音采集已排队"；程序判断应使用 state 或 report.error.code。
  std::string submitted_at; // 受理时的 UTC，例 "2026-11-16T03:20:10Z"；由队列生成，可能早于 report.started_at。
  SoundOperationRequest request; // 原请求，供重复请求比对和执行前复核。
  OperationReport report;       // 与其他路线共用的操作记录。
  std::string batch_id; // 成功后保存批次 ID，例 "sound-1a2b3c4d-1-sound"；未成功时为空串，不保存样本数组。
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
  OperationReply submit(std::size_t sensor_index, const SoundOperationRequest &request);
  // 只在指定传感器的任务表中查询，返回独立副本。
  // operation_id 填 submit 返回的 id，例 "sound-1a2b3c4d-1"；不要填批次 ID（末尾带 -sound）。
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
    std::deque<std::string> pending_operation_ids; // 等待中的任务 ID，如 {"sound-1a2b3c4d-2"}；不放客户端去重 ID。
    std::map<std::string, SoundOperation> operations_by_id; // 键为任务 ID，如 "sound-1a2b3c4d-1"；值为该任务的完整状态。
    std::map<std::string, std::string> operation_ids_by_request_id; // 客户端去重 ID → 任务 ID，例 {"capture-20261116-001", "sound-1a2b3c4d-1"}。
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
  std::string run_id_; // random_device 生成的十六进制文本，如 "1a2b3c4d"（示意），自动拼入任务 ID；外部不解析或手填。
  std::uint64_t next_operation_number_ = 0; // 本次运行内递增的任务序号。
};

} // namespace edgesense
