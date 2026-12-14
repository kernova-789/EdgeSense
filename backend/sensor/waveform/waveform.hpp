#pragma once

#include "domain/observation.hpp"
#include "sensor/iio/device_io.hpp"
#include "sensor/iio/iio.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace edgesense {

inline constexpr std::size_t waveform_samples_per_packet = 64;

struct WaveformParameters {
  std::size_t sample_count = 0;
  std::size_t buffer_length = 0;
  std::uint32_t rate_millihz = 0;
  std::chrono::milliseconds timeout{};
  std::optional<std::array<double, 3>> acceleration_scales;
};

Result<std::array<double, 3>> read_raw_acceleration_scales(IioDeviceIo &io, const DeviceMapping &mapping);
Result<std::size_t> read_waveform_stream_buffer_length(IioDeviceIo &io, const DeviceMapping &mapping, DeviceRole role);
bool valid_waveform_sampling_rate_millihz(DeviceRole role, std::uint32_t rate_millihz);

// value 为触发请求值：声音固定填 "1"，振动填 "default" 或 1024～32768 的二次幂整数文本（例 "4096"）。
Result<WaveformParameters> read_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const std::string &value);
std::optional<Error> verify_waveform_parameters(IioDeviceIo &io, const DeviceMapping &mapping,
    DeviceRole role, const WaveformParameters &parameters, const WaveformStatus &completed);

// text 为 raw/sound_*capture_status 原文，例 "active_id=0 id=7 source=2 expected_samples=4096 ..."。
Result<WaveformStatus> parse_waveform_status(const std::string &text, DeviceRole role);
// text 为 raw/sound_capture_history 多行原文（首行 "first_seq=1 last_seq=2"，次行列头，其后每行一条记录）。
Result<WaveformHistory> parse_waveform_history(const std::string &text, DeviceRole role);

class AttributeReader;
std::optional<WaveformStatus> observe_waveform_status(AttributeReader &reader, DeviceRole role);
void observe_waveform_telemetry(AttributeReader &reader, DeviceRole role, WaveformObservation &target);

// alternating_enabled 为 feature/sensor_alternating_{raw,sound}_en 的节点原文，例 "1" 或 "0"，未读到时为 nullopt。
bool schedule_selects_waveform_automatic(const AcquisitionState &state, DeviceRole role,
    const std::optional<std::string> &alternating_enabled);

std::optional<Error> waveform_capture_precondition(const DeviceObservation &device, DeviceRole role,
    bool in_progress = false, bool stream_owned = false);

// expected_identity 填上轮观测得到的 sysfs_identity 多行指纹；为空串则跳过进入前预校验。
WaveformCaptureOutcome capture_waveform(IioDeviceIo &io, const DeviceMapping &mapping,
    const DeviceOperation &task, const std::atomic<bool> &stopping, const std::string &expected_identity = {},
    const CaptureDeadlineObserver &on_deadline = {}, std::optional<std::chrono::milliseconds> timeout_override = {});

struct ManualWaveformTicket {
  std::string operation_id;      // 本次手动采集任务 ID，例 "raw-9a3f01c8-0-1"。
  std::string requested_value;   // 触发参数：声音填 "1"，振动填 "default" 或二次幂点数文本（例 "4096"）。
  std::string revision;          // 期望配置指纹（SensorConfig::revision），例 "cfg-9ab7d2"。
  std::string device_generation; // 期望设备代次标识，例 "device-9a3f01c8-0-1"。
  CaptureDeadlineObserver on_deadline;
  std::optional<std::chrono::milliseconds> timeout_override;
};

// 管理单条波形路线的连续自动收流，并支持在同一已启用流上无损穿插手动单批采集。
class WaveformStreamBridge {
public:
  WaveformStreamBridge() = default;
  WaveformStreamBridge(const WaveformStreamBridge &) = delete;
  WaveformStreamBridge &operator=(const WaveformStreamBridge &) = delete;

  // revision 例 "cfg-9ab7d2"；device_generation 例 "device-9a3f01c8-0-1"；
  // batch_prefix 为自动批次 ID 前缀（例 "auto-raw-9a3f01c8-0"，最终拼成 "auto-raw-9a3f01c8-0-42"）；expected_identity 为 sysfs_identity 多行指纹。
  OperationReport run(IioDeviceIo &io, const DeviceMapping &mapping, DeviceRole role,
      const std::string &revision, const std::string &device_generation, const std::string &batch_prefix,
      const std::string &expected_identity, const std::atomic<bool> &stopping,
      const std::function<bool()> &keep_running,
      const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_automatic_batch,
      const std::function<void(bool, const std::optional<Error> &)> &on_state_change = {});

  bool is_streaming() const;
  std::optional<Error> wait_until_streaming(std::chrono::steady_clock::time_point deadline,
      const std::atomic<bool> &stopping);

  WaveformCaptureOutcome capture_manual(const ManualWaveformTicket &ticket, const std::atomic<bool> &stopping);

private:
  // 手动采集线程与连续收流线程之间交接单次手动批次结果的同步信箱（由调用方在栈上创建）。
  struct ManualWaiter {
    std::uint64_t previous_id = 0;         // 触发前上一次手动批次 ID，用于过滤掉旧的手动批次。
    std::size_t expected_samples = 0;      // 本次手动请求期望收到的样本点数（声音 4096，振动 1024～32768）。
    std::shared_ptr<WaveformBatch> batch;  // 收流线程拼装并校验通过后交回的手动波形批次。
    std::optional<Error> error;            // 收流期间若手动批次残缺、质量异常或流关闭，由流线程写入错误原因。
    bool finished = false;                 // 交接完成标志（成功交付 batch 或写入 error 后置 true 并唤醒等待方）。
  };

  mutable std::mutex mutex_;               // 保护本桥接对象所有跨线程共享状态（mutable 允许 const 查询加锁）。
  std::condition_variable cv_;             // 用于通知流就绪、手动批次交接完成及退出前等待在途手动任务收尾。
  IioDeviceIo *io_ = nullptr;              // 借用当前活跃收流线程持有的 IIO 句柄（非拥有），供 capture_manual 复用；停流前清零。
  DeviceMapping mapping_;                  // 当前连续流绑定的设备物理路径映射快照。
  DeviceRole role_ = DeviceRole::raw;      // 当前连续流服务的波形角色（DeviceRole::raw 或 DeviceRole::sound）。
  std::string initial_clock_;              // 启动连续流时读回的 current_timestamp_clock 名称，例 "realtime"、"monotonic" 或 "unknown"。
  bool starting_ = false;                  // 连续流正在初始化/开启 Buffer 的过渡标志。
  bool streaming_ = false;                 // 连续流是否已就绪并处于正常收流中。
  std::optional<Error> last_error_;        // 最近一次收流启动失败或异常退出时的错误，供 wait_until_streaming 返回。
  ManualWaiter *active_manual_ = nullptr;  // 指向当前正在等流的手动任务信箱；等待一结束即在锁内清零，避免悬垂指针。
  bool manual_inflight_ = false;           // 是否有 capture_manual 正在借用 io_（覆盖准备→等待→校验全程）；停流前须等其归零。
};

} // namespace edgesense
