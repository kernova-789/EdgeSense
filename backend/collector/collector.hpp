#pragma once

#include "domain/observation.hpp"

#include <atomic>
#include <functional>

namespace edgesense {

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

// 每台设备有独立的周期观察与串行任务执行。
class Collector {
public:
  using WaveformExecutor = std::function<WaveformCaptureOutcome(std::size_t, const DeviceOperation &,
      const std::atomic<bool> &, const CaptureDeadlineObserver &)>;

  explicit Collector(CollectionConfig config, WaveformExecutor waveform_executor = {});
  ~Collector();
  Collector(const Collector &) = delete;
  Collector &operator=(const Collector &) = delete;

  void start();
  void stop();
  void collect_once();
  std::vector<DeviceObservation> observations() const;
  DeviceObservation observation(std::size_t sensor_index) const;
  ServiceReadiness readiness() const;
  const CollectionConfig &config() const { return config_; }
  OperationReply submit_operation(std::size_t sensor_index, const OperationRequest &request);
  OperationReply operation(std::size_t sensor_index, const std::string &operation_id) const;

private:
  struct Device;
  void observe_periodically(Device &device);
  void run_operations(Device &device);
  void refresh(Device &device);
  void refresh_control_attributes(Device &device);
  void execute_operation(Device &device, const DeviceOperation &operation);
  std::optional<Error> request_binding_error(const Device &device, const OperationRequest &request) const;
  std::optional<Error> readiness_error(const Device &device, DeviceRole route, bool check_submission) const;
  std::optional<Error> queue_error(const Device &device) const;

  CollectionConfig config_;
  WaveformExecutor waveform_executor_;
  std::string run_id_;
  std::atomic<bool> stopping_{true};
  std::vector<std::unique_ptr<Device>> devices_;
};

} // namespace edgesense
