#pragma once

#include "storage/mapper.hpp"
#include <edgesense_replay/store.hpp>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <variant>

namespace edgesense {

struct StorageLedger {
  std::uint64_t enqueued_batches = 0;
  std::uint64_t committed_batches = 0;
  std::uint64_t replayed_batches = 0;
  std::uint64_t inserted_records = 0;
  std::uint64_t duplicate_records = 0;
  std::uint64_t busy_retries = 0;
  std::uint64_t dropped_batches = 0;
  std::uint64_t failed_batches = 0;
  std::size_t queued_batches = 0;
  std::size_t queued_bytes = 0;
  std::uint64_t maintenance_runs = 0;
  std::int64_t records_deleted = 0;
  std::int64_t events_deleted = 0;
  std::int64_t receipts_deleted = 0;
  std::optional<Error> last_error;
};

edgesense::replay::Config make_replay_config(const StorageConfig &config,
                                             edgesense::replay::OpenMode mode);
Error map_replay_error(const edgesense::replay::Error &error);

// 有界异步入库队列与独立维护线程：样本字节编码与磁盘写入均在后台线程完成，不阻塞实时采集。
class StorageIngestor {
public:
  explicit StorageIngestor(StorageConfig config);
  ~StorageIngestor();
  StorageIngestor(const StorageIngestor &) = delete;
  StorageIngestor &operator=(const StorageIngestor &) = delete;

  void start();
  void stop();
  bool flush(std::chrono::milliseconds timeout = std::chrono::seconds{10});

  bool enqueue(PreparedStorageBatch batch);
  // device_generation 为设备代次标识，例 "device-9a3f01c8-0-1"；operation_id 为手动采集任务 ID，例 "feature-9a3f01c8-0-1"。
  bool record_periodic_feature(const SensorConfig &sensor, const FeatureObservation &feature,
                               const std::string &device_generation);
  bool record_manual_feature(const SensorConfig &sensor, const FeatureObservation &feature,
                             const std::string &device_generation, const std::string &operation_id);
  bool record_waveform(const SensorConfig &sensor, DeviceRole role,
                       std::shared_ptr<const WaveformBatch> batch);
  bool record_waveform(const SensorConfig &sensor, DeviceRole role, const WaveformBatch &batch);

  StorageLedger ledger() const;
  Result<edgesense::replay::MaintenanceResult> maintain_now();

  template <typename Fn>
  auto with_writer(Fn &&fn) -> decltype(fn(std::declval<edgesense::replay::Store &>())) {
    std::lock_guard<std::mutex> lock(writer_mutex_);
    return fn(*writer_store_);
  }

private:
  struct DeferredFeatureBatch {
    SensorConfig sensor;
    FeatureObservation feature;
    std::string device_generation; // 设备代次标识，例 "device-9a3f01c8-0-1"。
    std::string batch_token;       // 批次幂等令牌，例周期 "device-9a3f01c8-0-1-auto-1" 或手动任务 ID。
    bool manual_capture = false;
    std::int64_t created_at_us = 0;
  };

  struct DeferredWaveformBatch {
    SensorConfig sensor;
    DeviceRole role = DeviceRole::raw;
    std::shared_ptr<const WaveformBatch> batch;
    std::int64_t created_at_us = 0;
  };

  struct QueuedTask {
    std::size_t estimated_bytes = 0;
    std::variant<PreparedStorageBatch, DeferredFeatureBatch, DeferredWaveformBatch> payload;
  };

  struct FeatureDedupState {
    std::string device_generation; // 上次入库时的设备代次标识，例 "device-9a3f01c8-0-1"；变化则重置去重序列。
    std::uint64_t config_version = 0;
    std::chrono::steady_clock::time_point sample_origin{};
    bool initialized = false;
    std::uint64_t sequence = 0;
  };

  bool can_enqueue_locked(std::size_t estimated_bytes) const noexcept;
  void reject_queue_full_locked();
  void push_task_locked(QueuedTask task);
  static std::optional<PreparedStorageBatch> materialize_task(QueuedTask &task);

  void run_writer();
  void run_maintenance();
  void commit_batch(const PreparedStorageBatch &batch);

  StorageConfig config_;
  std::unique_ptr<edgesense::replay::Store> writer_store_;
  std::unique_ptr<edgesense::replay::Store> maintenance_store_;
  std::mutex writer_mutex_;
  std::mutex maintenance_mutex_;

  mutable std::mutex mutex_;
  std::condition_variable queue_cv_;
  std::condition_variable idle_cv_;
  std::condition_variable maintenance_cv_;
  std::deque<QueuedTask> queue_;
  std::size_t queued_bytes_ = 0;
  bool writer_busy_ = false;
  bool running_ = false;
  bool stopping_ = false;
  StorageLedger ledger_;

  std::map<std::string, FeatureDedupState> feature_dedup_; // 键为传感器配置 ID（SensorConfig::id），例 "sensor-1"。
  std::map<std::pair<std::string, DeviceRole>, std::string> last_waveform_id_; // 键为 {sensor_id, role}，值为上次已入库的 WaveformBatch::id（例 "auto-raw-9a3f01c8-0-42"）。

  std::thread writer_worker_;
  std::thread maintenance_worker_;
};

} // namespace edgesense
