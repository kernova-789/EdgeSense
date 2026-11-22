#pragma once
#include "domain/operation.hpp"
#include "domain/sound_contract.hpp"
namespace edgesense {
// 驱动 sound_capture_status 的只读状态，不表示用户态已取得完整声音批次。
struct SoundStatus {
  bool active = false;                  // 驱动是否正在执行声音采集。
  std::uint32_t packets = 0;             // 最近一次采集收到的包数。
  std::uint32_t sequence_gaps = 0;       // 包序号异常计数。
  std::uint32_t crc_errors = 0;          // CRC 校验错误计数。
  std::uint32_t ignored_bytes = 0;       // 未被有效协议数据采用的字节数。
  std::uint32_t buffer_drops = 0;        // 驱动发布到 IIO buffer 时的丢弃计数。
  std::uint32_t captures = 0;            // 驱动累计完成次数，可回绕或因重启归零。
  std::int32_t error = 0;                // 驱动返回码，0 成功，负数为 errno。
};

// 仅在完整性校验和 Buffer 清理均成功后发布；声音保持未标定的原始计数。
struct SoundBatch {
  std::string id; // 批次 ID，由 operation_id 加 "-sound" 生成；例 "sound-1a2b3c4d-1-sound"，不需手填。
  std::string operation_id; // 产生本批次的任务 ID；例 "sound-1a2b3c4d-1"；用于关联任务，不能拿另一次任务的 ID 代替。
  std::string revision; // 复制采集所绑定的 SensorConfig::revision；例 "cfg-9ab7d2"；与驱动 config_version 数字不是同一概念。
  std::string device_generation; // 复制任务绑定的设备代次；例 "device-314159265-0-1"；重连后新批次应属于新的代次。
  std::string completed_at; // 主机完成本批次校验时的 UTC，例 "2026-11-16T03:20:11Z"；发布仍要等清理成功，不是采样起点。
  std::string source_clock; // 读自声音节点 current_timestamp_clock；例 "realtime" 或 "monotonic"，节点不存在时 "unknown"；不手填、不凭时间戳数值猜。
  double sample_rate_hz = SoundHardwareContract::sample_rate_hz; // 已核对的声音采样率，Hz。
  std::vector<std::int32_t> samples;     // 顺序排列的未标定声音计数。
  std::int64_t first_iio_timestamp_ns = 0; // 第一条记录的主机 IIO 时间戳，ns。
  std::int64_t last_iio_timestamp_ns = 0;  // 最后一条记录的主机 IIO 时间戳，ns。
  SoundStatus quality;                  // 本任务最终驱动状态，作为质量证据。
};


struct SoundCaptureOutcome {
  std::shared_ptr<const SoundBatch> batch;
  OperationReport report;
};

struct SoundObservation {
  std::optional<SoundStatus> status;
  std::shared_ptr<const SoundBatch> batch;
  std::chrono::steady_clock::time_point batch_observed_at{};
  bool busy = false;
  bool waiting_cleanup = false;
  bool cleanup_required = false;
};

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

} // namespace edgesense
