#pragma once
#include "domain/types.hpp"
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
  std::string id;                       // 服务生成的批次 ID，不单独依赖驱动完成计数。
  std::string operation_id;             // 产生该批数据的任务 ID。
  std::string revision;                 // 采集时绑定的配置修订。
  std::string device_generation;        // 采集时绑定的设备代次。
  std::string at;                       // 服务确认完成的 UTC 时间，不是传感器采样起点。
  std::string source_clock;             // IIO 源时间戳所属时钟。
  double sample_rate = SoundHardwareContract::frequency; // 已核对的声音采样率，Hz。
  std::vector<std::int32_t> samples;     // 顺序排列的未标定声音计数。
  std::int64_t first_iio_timestamp_ns = 0; // 第一条记录的主机 IIO 时间戳，ns。
  std::int64_t last_iio_timestamp_ns = 0;  // 最后一条记录的主机 IIO 时间戳，ns。
  SoundStatus quality;                  // 本任务最终驱动状态，作为质量证据。
};


struct SoundObservation {
  bool supported = false;
  std::optional<SoundStatus> status;
  std::shared_ptr<const SoundBatch> batch;
  std::chrono::steady_clock::time_point batch_observed_at{};
  bool busy = false;
  bool waiting_cleanup = false;
  bool cleanup_required = false;
};
} // namespace edgesense
