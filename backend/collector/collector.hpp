#pragma once

#include "domain/observation.hpp"

#include <array>
#include <atomic>
#include <functional>

namespace edgesense {

struct ValidatedOperation;
class StorageService;

enum class OperationDisposition {
  found, accepted, invalid_request, not_found, conflict, capacity_exhausted, unsupported, stopped
};

struct OperationReply {
  std::optional<DeviceOperation> operation;
  std::optional<Error> error;
  OperationDisposition disposition = OperationDisposition::accepted;
};

struct ServiceReadiness {
  std::size_t configured_sensors = 0;
  std::size_t ready_sensors = 0;
  std::size_t acquiring_sensors = 0;
  bool ready() const { return ready_sensors == configured_sensors; }
};

// 每台设备拥有独立的周期观察、按需启停的自动波形收流与串行控制/手动任务队列。
class Collector {
public:
  using WaveformExecutor = std::function<WaveformCaptureOutcome(std::size_t, const DeviceOperation &,
      const std::atomic<bool> &, const CaptureDeadlineObserver &)>;
  using FeatureExecutor = std::function<FeatureCaptureOutcome(std::size_t, const DeviceOperation &,
      const std::atomic<bool> &, const CaptureDeadlineObserver &)>;
  // ConfigurationExecutor 的 map 键为完整属性键（例 "feature/sensor_baudrate"），值为待写文本（例 "115200"）。
  using ConfigurationExecutor = std::function<OperationReport(std::size_t, const DeviceOperation &,
      const std::map<std::string, std::string> &, const std::atomic<bool> &, const CaptureDeadlineObserver &)>;
  // StreamExecutor：revision 例 "cfg-9ab7d2"；device_generation 例 "device-9a3f01c8-0-1"；batch_prefix 例 "auto-raw-9a3f01c8-0"。
  using StreamExecutor = std::function<OperationReport(std::size_t, DeviceRole,
      const std::string &revision, const std::string &device_generation, const std::string &batch_prefix,
      const std::atomic<bool> &stopping, const std::function<bool()> &keep_running,
      const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_automatic_batch,
      const std::function<void(bool, const std::optional<Error> &)> &on_state_change)>;

  struct Executors {
    WaveformExecutor waveform;
    FeatureExecutor feature;
    ConfigurationExecutor configuration;
    StreamExecutor stream;
  };

  explicit Collector(CollectionConfig config, WaveformExecutor waveform_executor = {});
  Collector(CollectionConfig config, Executors executors);
  ~Collector();
  Collector(const Collector &) = delete;
  Collector &operator=(const Collector &) = delete;

  void start();
  void stop();
  void collect_once();
  void attach_storage(StorageService *storage) { storage_ = storage; }
  StorageService *storage() const { return storage_; }
  std::vector<DeviceObservation> observations() const;
  DeviceObservation observation(std::size_t sensor_index) const;
  ServiceReadiness readiness() const;
  const CollectionConfig &config() const { return config_; }
  OperationReply submit_operation(std::size_t sensor_index, const OperationRequest &request);
  // operation_id 为 submit_operation 生成的任务 ID，例 "raw-9a3f01c8-0-1" 或 "config-9a3f01c8-0-2"。
  OperationReply operation(std::size_t sensor_index, const std::string &operation_id) const;

private:
  struct Device;
  struct PreparedExecution;
  struct OperationExecutionResult;
  struct PendingStorageHandoff;

  void observe_periodically(Device &device);
  void run_operations(Device &device);
  void run_waveform_stream(Device &device, std::size_t role_index);
  void refresh(Device &device);
  void refresh_control_attributes(Device &device, bool force = false);

  void execute_operation(Device &device, const DeviceOperation &operation, const ValidatedOperation &plan);
  PreparedExecution prepare_operation_execution(Device &device, const DeviceOperation &operation,
                                                const ValidatedOperation &plan);
  // 以下各内部执行方法的 identity 均为 sysfs_identity 多行指纹；operation_id 例 "raw-9a3f01c8-0-1"。
  OperationExecutionResult dispatch_operation_execution(Device &device, const DeviceOperation &operation,
      const ValidatedOperation &plan, const DeviceMapping &mapping, const std::string &identity,
      const CaptureDeadlineObserver &on_deadline);
  OperationExecutionResult execute_feature_operation(Device &device, const DeviceOperation &operation,
      const DeviceMapping &mapping, const std::string &identity, const CaptureDeadlineObserver &on_deadline);
  OperationExecutionResult execute_waveform_operation(Device &device, const DeviceOperation &operation,
      DeviceRole route, const DeviceMapping &mapping, const std::string &identity,
      const CaptureDeadlineObserver &on_deadline);
  OperationExecutionResult execute_configuration_operation(Device &device, const DeviceOperation &operation,
      const ValidatedOperation &plan, const DeviceMapping &mapping, const std::string &identity,
      const CaptureDeadlineObserver &on_deadline);
  PendingStorageHandoff commit_operation_outcome(Device &device, const std::string &operation_id,
      const ValidatedOperation &plan, OperationExecutionResult &&executed);
  void persist_operation_outcome(std::size_t sensor_index, DeviceRole route,
      const std::string &operation_id, const PendingStorageHandoff &handoff);

  std::array<bool, 2> stream_owned_flags(const Device &device) const;
  std::optional<Error> request_binding_error(const Device &device, const OperationRequest &request) const;
  std::optional<Error> waveform_route_error(const Device &device, DeviceRole route, bool check_submission) const;
  std::optional<Error> operation_readiness_error(const Device &device, const ValidatedOperation &plan,
                                                 bool check_submission) const;
  std::optional<Error> queue_error(const Device &device) const;

  CollectionConfig config_;
  Executors executors_;
  StorageService *storage_ = nullptr;
  std::string run_id_; // 本进程启动生成的 16 位十六进制运行 ID，例 "9a3f01c8b4e27d10"，用于拼接任务/批次/代次标识。
  std::atomic<bool> stopping_{true};
  std::vector<std::unique_ptr<Device>> devices_;
};

} // namespace edgesense
