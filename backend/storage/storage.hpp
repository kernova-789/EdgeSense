#pragma once

#include "storage/ingestor.hpp"
#include <edgesense_replay/backup.hpp>
#include <edgesense_replay/plot.hpp>
#include <edgesense_replay/slice.hpp>
#include <edgesense_replay/store.hpp>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>

namespace edgesense {

struct StorageStatus {
  StorageConfig config;
  StorageLedger ledger;
  edgesense::replay::StorageSpaceInfo space;
  edgesense::replay::BatchStateInfo batch_state;
};

// 后端统一历史存储服务门面：封装异步入库、并发只读查询池、重型导出隔离连接、诊断事件与在线备份。
class StorageService {
public:
  static constexpr std::size_t reader_pool_size = 4;

  explicit StorageService(StorageConfig config);
  ~StorageService();
  StorageService(const StorageService &) = delete;
  StorageService &operator=(const StorageService &) = delete;

  void start();
  void stop();
  bool flush(std::chrono::milliseconds timeout = std::chrono::seconds{10});

  const StorageConfig &config() const { return config_; }

  // device_generation 为设备代次标识，例 "device-9a3f01c8-0-1"；operation_id 为手动采集任务 ID，例 "feature-9a3f01c8-0-1"。
  bool record_periodic_feature(const SensorConfig &sensor, const FeatureObservation &feature,
                               const std::string &device_generation);
  bool record_manual_feature(const SensorConfig &sensor, const FeatureObservation &feature,
                             const std::string &device_generation, const std::string &operation_id);
  bool record_waveform(const SensorConfig &sensor, DeviceRole role,
                       std::shared_ptr<const WaveformBatch> batch);

  Result<StorageStatus> status() const;
  Result<edgesense::replay::SeriesSummaryPage> list_series_summaries(
      std::size_t limit = 100,
      std::optional<edgesense::replay::SeriesCursor> cursor = {},
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  Result<edgesense::replay::Page<edgesense::replay::AssessedRecord>> query_assessed(
      const edgesense::replay::Query &query,
      std::size_t limit = 500,
      std::optional<edgesense::replay::Cursor> cursor = {},
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  // channels 为要绘图的通道名列表，例振动 {"x", "y", "z"} 或声音 {"sound"}（空表按序列默认通道）。
  Result<edgesense::replay::MultiChannelPlotWindow> plot_series(
      const edgesense::replay::SeriesQuery &query,
      const std::vector<std::string> &channels,
      std::size_t buckets,
      const edgesense::replay::MultiPlotOptions &options = {},
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  Result<edgesense::replay::GlobalOverview> global_overview(
      const edgesense::replay::StatsRequest &request,
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  // cursor 为上一页返回的不透明分页游标令牌（由 Replay 生成）；首页传 nullopt。
  Result<edgesense::replay::EventSearchPage> search_events(
      const edgesense::replay::EventSearchQuery &query,
      std::size_t limit = 200,
      std::optional<std::string> cursor = {},
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  Result<edgesense::replay::EventSearchSummary> summarize_events(
      const edgesense::replay::EventSearchQuery &query,
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  // 以下事件接口中的 id 为 Replay 诊断事件唯一 ID，例 "alarm:sensor-1:temp" 或用户创建的事件 ID；
  // note 为操作员填写的确认/备注说明文本，例 "现场巡检已确认轴承温升"。
  Result<edgesense::replay::EventRevision> get_event(
      const std::string &id,
      std::optional<std::int64_t> revision = {}) const;

  Result<edgesense::replay::Page<edgesense::replay::AssessedRecord>> event_data_assessed(
      const std::string &id,
      std::size_t limit = 500,
      std::optional<edgesense::replay::Cursor> cursor = {},
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  Result<edgesense::replay::EventMutationResult> create_event(
      const edgesense::replay::Event &event,
      const edgesense::replay::EventOperation &operation);

  Result<edgesense::replay::EventMutationResult> revise_event(
      const edgesense::replay::Event &event,
      std::int64_t expected_revision,
      const edgesense::replay::EventOperation &operation);

  Result<edgesense::replay::EventMutationResult> revoke_event(
      const std::string &id,
      std::int64_t expected_revision,
      const edgesense::replay::EventOperation &operation);

  Result<edgesense::replay::EventMutationResult> set_event_confirmation(
      const std::string &id,
      std::int64_t expected_revision,
      bool confirmed,
      const std::string &note,
      const edgesense::replay::EventOperation &operation);

  Result<edgesense::replay::EventMutationResult> note_event(
      const std::string &id,
      std::int64_t expected_revision,
      const std::string &note,
      const edgesense::replay::EventOperation &operation);

  Result<edgesense::replay::SliceResult> export_slice(
      const edgesense::replay::SliceRequest &request,
      std::optional<edgesense::replay::Snapshot> snapshot = {}) const;

  Result<edgesense::replay::MaintenanceResult> maintain_now();

#if REPLAY_HAS_BACKUP
  Result<edgesense::replay::BackupResult> create_backup(const std::filesystem::path &target_directory) const;
  Result<edgesense::replay::BackupResult> verify_backup(const std::filesystem::path &backup_directory) const;
#endif

private:
  template <typename Fn> auto read_replay(Fn fn) const;
  template <typename Fn> auto write_replay(Fn fn);

  struct ReaderSlot {
    mutable std::mutex mutex;
    std::unique_ptr<edgesense::replay::Store> store;
  };

  template <typename Fn>
  auto with_reader(Fn &&fn) const -> decltype(fn(std::declval<edgesense::replay::Store &>())) {
    const std::size_t start_idx = next_reader_.fetch_add(1, std::memory_order_relaxed);
    for (std::size_t offset = 0; offset < reader_pool_size; ++offset) {
      auto &slot = readers_[(start_idx + offset) % reader_pool_size];
      std::unique_lock<std::mutex> lock(slot.mutex, std::try_to_lock);
      if (lock.owns_lock()) return fn(*slot.store);
    }
    auto &fallback = readers_[start_idx % reader_pool_size];
    std::lock_guard<std::mutex> lock(fallback.mutex);
    return fn(*fallback.store);
  }

  StorageConfig config_;
  StorageIngestor ingestor_;
  std::array<ReaderSlot, reader_pool_size> readers_;
  mutable std::atomic<std::size_t> next_reader_{0};
  mutable std::mutex export_mutex_;
  std::unique_ptr<edgesense::replay::Store> export_reader_store_;
};

} // namespace edgesense
