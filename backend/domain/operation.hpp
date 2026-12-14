#pragma once

#include "common/support.hpp"
#include "domain/types.hpp"
#include <exception>
#include <functional>

namespace edgesense {

// 描述某项设备能力（采集、配置、升级等）的支持与当前可用状态。
struct CaptureAvailability {
  bool supported = false; // 当前设备型号是否支持该能力。
  std::optional<Error> unavailable = Error{"initializing", "等待设备就绪"}; // 当前不可用原因；nullopt 表示可用。
};

// 先发布准备阶段期限，准备好后更新为本批收流期限。
using CaptureDeadlineObserver = std::function<void(std::chrono::steady_clock::time_point)>;

// 驱动 sensor_acquisition_status 的一次原子状态读回。
// 以下字符串由 sensor_acquisition_status 解析得到，不是待下发配置；默认空串表示尚未取得有效状态。
struct AcquisitionState {
  std::string connection; // 连接阶段：startup/matching/switching/configuring/verifying/ready/backoff/stopped；例 "ready"。
  std::string route; // 当前实际路线为 "none"、"feature"、"raw" 或 "sound"。
  bool busy = false;
  bool manual_active = false;
  bool manual_pending = false;
  bool feature_valid = false; //驱动特征缓存当前是否有效
  std::string idle_reason; // 驱动原因文本，例如 "interval"、"manual_queued" 或 "off"。
  std::string requested_mode; // 自动采集模式为 "feature"、"raw"、"sound"、"alternating" 或 "off"。
  std::string applied_mode; // 已生效的自动采集模式。首次应用配置前为 "none"。
  std::uint64_t config_version = 0;
  std::uint64_t applied_config_version = 0;
  bool config_pending() const { return config_version != applied_config_version; }
};

struct AcquisitionSnapshot {
  AcquisitionState state;
  std::string observed_at; // 本次状态读回的 UTC，例 "2026-11-16T03:20:10Z"；由读取函数生成，不是传感器采样时刻。
};

enum class OperationKind { observation, feature_capture, batch_capture, configuration };
inline const char *operation_kind_name(OperationKind kind) {
  switch (kind) {
  case OperationKind::observation: return "observation";
  case OperationKind::feature_capture: return "feature_capture";
  case OperationKind::batch_capture: return "batch_capture";
  case OperationKind::configuration: return "configuration";
  }
  return "observation";
}
enum class OperationPhase { preparing, reading, validating, cleaning_up, completed, failed };
inline const char *operation_phase_name(OperationPhase phase) {
  switch (phase) {
  case OperationPhase::preparing: return "preparing";
  case OperationPhase::reading: return "reading";
  case OperationPhase::validating: return "validating";
  case OperationPhase::cleaning_up: return "cleaning_up";
  case OperationPhase::completed: return "completed";
  case OperationPhase::failed: return "failed";
  }
  return "failed";
}

// 写完配置参数后，再从驱动重新读回来确认实际生效的值（value，例 "115200"、"alternating"）和读回 UTC 时间（at，例 "2026-11-16T03:20:11Z"）。
struct SettingReadback { std::string value, at; };

// 每个设备、每次操作独立持有；仅记录公共语义，不含声音包计数等业务字段。
struct OperationReport {
  DeviceRole route = DeviceRole::feature;
  OperationKind kind = OperationKind::observation;
  OperationPhase phase = OperationPhase::preparing;
  std::string started_at; // 操作开始执行的 UTC，例 "2026-11-16T03:20:10Z"；未执行/仍排队时可为空；由操作上下文生成。
  std::string finished_at; // 操作结束的 UTC，例 "2026-11-16T03:20:11Z"；尚未结束为空；由 finish_operation 生成。
  std::optional<AcquisitionSnapshot> before_state;
  std::optional<AcquisitionSnapshot> after_state;
  std::optional<Error> error;
  bool cleanup_required = false;
  std::vector<Error> cleanup_errors;
  std::map<std::string, SettingReadback> readback; // 键为完整属性键，例 "feature/sensor_baudrate"；值为写后读回快照。
  bool succeeded() const { return phase == OperationPhase::completed && !error && !cleanup_required; }
};

inline void finish_operation(OperationReport &report) {
  if (report.cleanup_required && !report.error)
    report.error = Error{"cleanup_required", "设备资源清理未确认"};
  report.phase = report.error ? OperationPhase::failed : OperationPhase::completed;
  if (report.finished_at.empty()) report.finished_at = utc_now();
}

class OperationContext {
public:
  OperationContext(OperationReport &report, DeviceRole route, OperationKind kind) : report_(report) {
    report_ = {};
    report_.route = route;
    report_.kind = kind;
    report_.started_at = utc_now();
  }
  ~OperationContext() noexcept {
    try { finish_operation(report_); }
    catch (...) { report_.phase = OperationPhase::failed; }
  }
  OperationContext(const OperationContext &) = delete;
  OperationContext &operator=(const OperationContext &) = delete;
  void phase(OperationPhase phase) { report_.phase = phase; }
  void before(const AcquisitionSnapshot &state) { report_.before_state = state; }
  void after(const AcquisitionSnapshot &state) { report_.after_state = state; }
  void fail(Error error) { if (!report_.error) report_.error = std::move(error); }
  void cleanup_error(Error error) {
    report_.cleanup_required = true;
    report_.cleanup_errors.push_back(std::move(error));
  }
  void cleanup_exception(const char *message) noexcept {
    report_.cleanup_required = true;
    try { report_.cleanup_errors.push_back({"cleanup_failed", message}); } catch (...) {}
  }
private:
  OperationReport &report_;
};

// 所有早退发生在回调中；公共上下文完成后调用方再发布数据，避免返回值与析构顺序耦合。
template<typename Function>
void run_operation(OperationReport &report, DeviceRole route, OperationKind kind, Function &&function) {
  OperationContext context(report, route, kind);
  try { if (auto error = function(context)) context.fail(*error); }
  catch (const std::exception &error) { context.fail({"operation_failed", error.what()}); }
  catch (...) { context.fail({"operation_failed", "设备操作出现未知异常"}); }
}

// 校验通过后直接交给队列和执行入口，采集任务只指定 kind 和 route。
struct ValidatedOperation {
  OperationKind kind = OperationKind::configuration;
  DeviceRole route = DeviceRole::feature;
  std::map<std::string, std::string> settings; // 配置类操作的键值表：键为完整属性键（例 "feature/sensor_baudrate"），值为待写文本（例 "115200"）；采集类操作为空。
  bool uses_serial = false;
  std::array<bool, waveform_roles.size()> pauses_waveform_stream{}; // 依次对应 raw、sound。
  std::array<bool, device_roles.size()> touched_roles{true};    // 依次对应 feature、raw、sound。
};

struct ConfigurationOutcome {
  OperationReport report;
  bool modified_serial_settings = false;
};

// 同一设备内，同一请求标识与参数返回同一任务。
struct OperationRequest {
  std::string attribute_key; // 单项请求填写完整属性键，如 "feature/sensor_raw_capture"；组合配置时为 "configuration"。
  std::string requested_value; // 单项请求填写触发文本或配置值；组合配置时为空串。
  std::string expected_revision; // 请求复制最新遥测 revision；例 "cfg-9ab7d2"，不能自行递增；用来拒绝过期配置请求。
  std::string expected_device_generation; // 请求复制最新 deviceGeneration；例 "device-314159265-0-1"；重连后须重新取得。
  std::string client_request_id; // 调用方为一次动作生成，如 "capture-20261116-001"；1～128 字节，仅 ASCII 字母/数字及 -_.:；重试同一动作复用它。
  std::map<std::string, std::string> settings; // 可选组合配置键值表；为空时按单键 attribute_key/requested_value 解释。

  bool same_parameters(const OperationRequest &other) const {
    const auto normalized_key = [](const OperationRequest &req) -> const std::string & {
      static const std::string config_key = "configuration";
      return (req.attribute_key.empty() && !req.settings.empty()) ? config_key : req.attribute_key;
    };
    return normalized_key(*this) == normalized_key(other) &&
           requested_value == other.requested_value &&
           settings == other.settings && expected_revision == other.expected_revision &&
           expected_device_generation == other.expected_device_generation;
  }
};

// 任务状态快照；保留请求和执行证据，样本本体放在所属路线的观察状态。
struct DeviceOperation {
  std::string id; // 队列自动生成：路线-运行号-设备下标-序号，例 "raw-314159265-0-1"；用此 ID 查询任务。
  std::string sensor_id; // 从配置复制稳定设备 ID，例 "sensor-1"；不是 IIO 编号或 serial0-0 父设备名。
  std::string state; // 队列设置的状态，仅 "queued"/"running"/"succeeded"/"failed"；例 "running"，不由调用方写入。
  std::string message; // 队列生成的可读进度/错误说明，例 "波形采集已排队"；程序判断应使用 state 或 report.error.code。
  std::string submitted_at; // 受理时的 UTC，例 "2026-11-16T03:20:10Z"；由队列生成，可能早于 report.started_at。
  OperationRequest request; // 原请求，供重复请求比对和执行前复核。
  OperationReport report;       // 与其他路线共用的操作记录。
  std::string batch_id; // 成功后保存批次 ID，例 "sound-1a2b3c4d-1-sound"；未成功时为空串，不保存样本数组。
};

} // namespace edgesense
