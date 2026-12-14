#pragma once
#include "domain/operation.hpp"
#include <functional>
#include <variant>
namespace edgesense {

// 波形采集来源枚举，底层类型为 uint32_t 以对齐驱动状态字段。
enum class WaveformSource : std::uint32_t { none = 0, automatic = 1, manual = 2 };

// 返回波形来源的字符串名称。
inline const char *waveform_source_name(WaveformSource source) {
  switch (source) {
  case WaveformSource::none: return "none";
  case WaveformSource::automatic: return "automatic";
  case WaveformSource::manual: return "manual";
  }
  return "none";
}

// 驱动波形状态。active_id 是在途批次，id 是上一次完成的批次。
struct WaveformStatus {
  std::uint64_t active_id = 0;            // 当前正在进行中的批次 ID（空闲时为 0）。
  std::uint64_t id = 0;                   // 最近一次已完成的批次 ID。
  std::uint32_t source = 0;               // 批次来源编码（对应 WaveformSource 数值）。
  std::uint32_t expected_samples = 0;     // 本批预期采集的样本数。
  std::uint32_t published_samples = 0;    // 驱动已实际发布到缓冲区的样本数。
  std::uint32_t sampling_rate_millihz = 0;// 实际采样率，单位 mHz。
  std::uint32_t packets = 0;              // 本批收到的数据包数量。
  std::uint32_t sequence_gaps = 0;        // 包序号跳变（丢包）次数。
  std::uint32_t crc_errors = 0;           // CRC 校验错误次数。
  std::uint32_t frame_errors = 0;         // 帧格式错误次数。
  std::uint32_t ignored_bytes = 0;        // 解析时忽略的无效字节数。
  std::uint32_t elapsed_ms = 0;           // 本批采集耗时，单位 ms。
  std::int32_t error = 0;                 // 驱动返回的状态错误码（0 表示正常）。
};

// 驱动波形历史记录中的单条已完成批次项。
struct WaveformHistoryEntry {
  std::uint64_t sequence = 0; // 历史列表中的递增序号。
  WaveformStatus result;      // 该序号对应批次的状态与质量统计。
};

// 驱动保留的近期波形完成历史窗口。
struct WaveformHistory {
  std::uint64_t first_sequence = 0;          // 当前历史窗口起始序号（空时为 0）。
  std::uint64_t last_sequence = 0;           // 当前历史窗口结束序号（空时为 0）。
  std::vector<WaveformHistoryEntry> entries; // 按序号连续排列的历史记录列表。
};

// 支持波形采集的端点角色集合。
inline constexpr std::array waveform_roles{DeviceRole::raw, DeviceRole::sound};

// 返回波形角色在 waveform_roles 中的顺序下标（raw → 0，sound → 1）；非波形角色（如 feature）返回 nullopt。
inline constexpr std::optional<std::size_t> waveform_role_ordinal(DeviceRole role) noexcept {
  for (std::size_t idx = 0; idx < waveform_roles.size(); ++idx) {
    if (waveform_roles[idx] == role) return idx;
  }
  return std::nullopt;
}

// 原始三轴振动波形采样负载。
struct VibrationSamples {
  std::vector<std::array<std::int16_t, 3>> counts; // 依次保存 X、Y、Z，三轴属于同一个 IIO 记录。
  std::array<double, 3> scales{}; // 每计数对应的 m/s²。
};
// 声音波形采样负载，保存各采样点的原始整数计数。
using SoundSamples = std::vector<std::int32_t>;
// 波形采样数据联合类型（三轴振动或声音）。
using WaveformSamples = std::variant<VibrationSamples, SoundSamples>;

// 通过批次和清理校验后发布。IIO 时间戳属于 source_clock，完成时间属于主机 UTC。
struct WaveformBatch {
  std::string id;                              // 后端生成的批次唯一标识，例手动 "raw-9a3f01c8-0-1-raw"、自动 "auto-raw-9a3f01c8-0-42"。
  std::string operation_id; // 手动单批关联对应任务 ID，例 "raw-9a3f01c8-0-1"；自动批次为空串。
  std::string revision;                        // 采集时传感器配置指纹（SensorConfig::revision），例 "cfg-9ab7d2"。
  std::string device_generation;               // 所属设备代次标识，例 "device-9a3f01c8-0-1"，用于区分重连前后数据。
  std::string completed_at;                    // 批次完成时的主机 UTC ISO 字符串，例 "2026-11-16T03:20:10Z"。
  std::optional<std::int64_t> completed_utc_us;// 批次完成时的主机 Unix UTC 微秒时间戳。
  std::string source_clock;                    // IIO 样本时间戳时钟源名称，例 "realtime"、"monotonic"、"boottime" 或 "unknown"。
  WaveformSource source = WaveformSource::manual; // 批次采集来源（自动流或手动采集）。
  double sample_rate_hz = 0;                   // 换算后的实际采样率，单位 Hz。
  std::int64_t first_iio_timestamp_ns = 0;     // 首个样本的 IIO 源时间戳，单位 ns。
  std::int64_t last_iio_timestamp_ns = 0;      // 末个样本的 IIO 源时间戳，单位 ns。
  WaveformStatus quality;                      // 驱动侧本批完成后的质量与计数统计。
  WaveformSamples samples;                     // 实际的振动或声音样本数组。
};

// 单次波形采集操作的返回结果。
struct WaveformCaptureOutcome {
  std::shared_ptr<const WaveformBatch> batch; // 采集成功时发布的批次数据；失败为空。
  OperationReport report;                     // 操作执行过程、状态快照与错误报告。
};

// 描述某项设备能力（采集、配置、升级等）的支持与当前可用状态。
struct CaptureAvailability {
  bool supported = false; // 当前设备型号是否支持该能力。
  std::optional<Error> unavailable = Error{"initializing", "等待设备就绪"}; // 当前不可用原因；nullopt 表示可用。
};

// 单个波形端点（raw 或 sound）聚合的实时观测快照。
struct WaveformObservation {
  std::optional<WaveformStatus> status;            // 周期读回的驱动当前波形状态。
  std::optional<WaveformStatus> manual_status;     // 最近一次手动波形状态节点读数。
  std::optional<WaveformHistory> history;          // 最近读回的驱动波形完成历史。
  std::shared_ptr<const WaveformBatch> batch;      // 最新发布的波形批次（自动或手动均会更新）。
  std::shared_ptr<const WaveformBatch> manual_batch; // 最近一次手动单批采集得到的批次。
  std::chrono::steady_clock::time_point batch_observed_at{}; // 收到最新 batch 时的单调时钟时刻（用于过期判定）。
  bool busy = false;                               // 是否有手动波形采集任务正在执行或排队。
  bool streaming = false;                          // 自动连续波形流当前是否活跃。
  bool waiting_cleanup = false;                    // 是否正在等待资源清理收尾。
  bool cleanup_required = false;                   // 资源清理未确认，需恢复后才能继续。
  std::optional<Error> stream_error;               // 自动连续波形流最近一次错误。
  CaptureAvailability capture;                     // 该波形路线的支持情况与可用性。
};

// 先发布准备阶段期限，准备好后更新为本批收流期限。
using CaptureDeadlineObserver = std::function<void(std::chrono::steady_clock::time_point)>;

} // namespace edgesense
