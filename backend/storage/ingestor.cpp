#include "storage/ingestor.hpp"

#include <cmath>

namespace edgesense {

edgesense::replay::Config make_replay_config(const StorageConfig &config,
                                             edgesense::replay::OpenMode mode) {
  edgesense::replay::Config rc;
  rc.directory = config.directory;
  rc.max_database_bytes = config.max_database_bytes;
  rc.min_free_bytes = config.min_free_bytes;
  rc.max_block_bytes = config.max_block_bytes;
  rc.max_batch_bytes = config.max_batch_bytes;
  rc.busy_timeout_ms = 5000;
  if (config.retention_seconds && *config.retention_seconds > 0)
    rc.retention_us = *config.retention_seconds * edgesense::replay::second;
  if (config.receipt_retention_seconds && *config.receipt_retention_seconds > 0)
    rc.receipt_retention_us = *config.receipt_retention_seconds * edgesense::replay::second;
  rc.open_mode = mode;
  return rc;
}

Error map_replay_error(const edgesense::replay::Error &error) {
  using EC = edgesense::replay::ErrorCode;
  const char *code = "replay_error";
  switch (error.code()) {
  case EC::invalid_argument: code = "invalid_request"; break;
  case EC::io: code = "storage_io_error"; break;
  case EC::busy: code = "storage_busy"; break;
  case EC::capacity: code = "storage_capacity_exceeded"; break;
  case EC::conflict: code = "storage_conflict"; break;
  case EC::corrupt: code = "storage_corrupt"; break;
  case EC::schema: code = "storage_schema_error"; break;
  case EC::stale_snapshot: code = "stale_snapshot"; break;
  case EC::invalid_state: code = "storage_invalid_state"; break;
  case EC::not_found: code = "not_found"; break;
  case EC::cancelled: code = "operation_cancelled"; break;
  case EC::timeout: code = "storage_timeout"; break;
  case EC::incomplete_backup: code = "incomplete_backup"; break;
  case EC::checksum_mismatch: code = "checksum_mismatch"; break;
  case EC::invalid_backup: code = "invalid_backup"; break;
  case EC::publication_uncertain: code = "publication_uncertain"; break;
  case EC::expired_batch: code = "expired_batch"; break;
  }
  std::string msg = error.what();
  if (!error.subject().empty()) msg += " (" + error.subject() + ")";
  return Error{code, std::move(msg)};
}

StorageIngestor::StorageIngestor(StorageConfig config) : config_(std::move(config)) {
  std::filesystem::create_directories(config_.directory);
  writer_store_ = std::make_unique<edgesense::replay::Store>(
      make_replay_config(config_, edgesense::replay::OpenMode::open_or_create));
  maintenance_store_ = std::make_unique<edgesense::replay::Store>(
      make_replay_config(config_, edgesense::replay::OpenMode::existing));
}

StorageIngestor::~StorageIngestor() { stop(); }

void StorageIngestor::start() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (running_) return;
  stopping_ = false;
  running_ = true;
  writer_worker_ = std::thread([this] { run_writer(); });
  maintenance_worker_ = std::thread([this] { run_maintenance(); });
}

void StorageIngestor::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!running_) return;
    stopping_ = true;
  }
  queue_cv_.notify_all();
  maintenance_cv_.notify_all();
  if (writer_worker_.joinable()) writer_worker_.join();
  if (maintenance_worker_.joinable()) maintenance_worker_.join();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
}

bool StorageIngestor::flush(std::chrono::milliseconds timeout) {
  std::unique_lock<std::mutex> lock(mutex_);
  return idle_cv_.wait_for(lock, timeout, [&] {
    return queue_.empty() && !writer_busy_;
  });
}

bool StorageIngestor::can_enqueue_locked(std::size_t estimated_bytes) const noexcept {
  if (stopping_ || queue_.size() >= config_.max_queue_batches) return false;
  if (estimated_bytes > config_.max_queue_bytes) return false;
  return queued_bytes_ <= config_.max_queue_bytes - estimated_bytes;
}

void StorageIngestor::reject_queue_full_locked() {
  ++ledger_.dropped_batches;
  ledger_.last_error = Error{"storage_queue_full", "历史入库接收队列已满或单批超出字节上限，丢弃超限批次"};
}

void StorageIngestor::push_task_locked(QueuedTask task) {
  queued_bytes_ += task.estimated_bytes;
  queue_.push_back(std::move(task));
  ++ledger_.enqueued_batches;
  ledger_.queued_batches = queue_.size();
  ledger_.queued_bytes = queued_bytes_;
  queue_cv_.notify_one();
}

bool StorageIngestor::enqueue(PreparedStorageBatch batch) {
  if (batch.records.empty()) return false;
  const std::size_t bytes = batch.estimated_bytes;
  bool dropped = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return false;
    if (!can_enqueue_locked(bytes)) {
      reject_queue_full_locked();
      dropped = true;
    } else {
      push_task_locked(QueuedTask{bytes, std::move(batch)});
    }
  }
  if (dropped) log_warn("storage", "入库队列拒绝超限预编码批次");
  return !dropped;
}

bool StorageIngestor::record_periodic_feature(const SensorConfig &sensor,
                                              const FeatureObservation &feature,
                                              const std::string &device_generation) {
  if (!feature.report.succeeded() || !feature.sample_age_ms || device_generation.empty())
    return false;
  const auto origin = feature.age_observed_at - std::chrono::milliseconds(*feature.sample_age_ms);
  const std::uint64_t cfg_ver = feature.report.after_state ?
      feature.report.after_state->state.config_version : 0ULL;
  const std::int64_t now_us = utc_now_us();

  bool dropped = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return false;
    auto &state = feature_dedup_[sensor.id];
    if (state.initialized && state.device_generation == device_generation &&
        state.config_version == cfg_ver) {
      const auto diff_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
          origin - state.sample_origin).count();
      if (std::abs(diff_ms) < 80) return false;
    }
    const std::string candidate_token = device_generation + "-auto-" + std::to_string(state.sequence + 1);
    const auto estimated = estimate_feature_batch_bytes(sensor, feature, device_generation, candidate_token);
    if (!estimated) return false;
    if (!can_enqueue_locked(*estimated)) {
      reject_queue_full_locked();
      dropped = true;
    } else {
      state.initialized = true;
      state.device_generation = device_generation;
      state.config_version = cfg_ver;
      state.sample_origin = origin;
      ++state.sequence;
      push_task_locked(QueuedTask{
          *estimated,
          DeferredFeatureBatch{sensor, feature, device_generation, candidate_token, false, now_us}});
    }
  }
  if (dropped) log_warn("storage", "入库队列已满，丢弃传感器周期特征批次：" + sensor.id);
  return !dropped;
}

bool StorageIngestor::record_manual_feature(const SensorConfig &sensor,
                                            const FeatureObservation &feature,
                                            const std::string &device_generation,
                                            const std::string &operation_id) {
  const auto estimated = estimate_feature_batch_bytes(sensor, feature, device_generation, operation_id);
  if (!estimated) return false;
  const std::int64_t now_us = utc_now_us();
  bool dropped = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return false;
    if (!can_enqueue_locked(*estimated)) {
      reject_queue_full_locked();
      dropped = true;
    } else {
      push_task_locked(QueuedTask{
          *estimated,
          DeferredFeatureBatch{sensor, feature, device_generation, operation_id, true, now_us}});
    }
  }
  if (dropped) log_warn("storage", "入库队列已满，丢弃手动特征批次：" + operation_id);
  return !dropped;
}

bool StorageIngestor::record_waveform(const SensorConfig &sensor, DeviceRole role,
                                      std::shared_ptr<const WaveformBatch> batch) {
  if (!batch) return false;
  const auto estimated = estimate_waveform_batch_bytes(sensor, role, *batch);
  if (!estimated) return false;
  const std::int64_t now_us = utc_now_us();
  bool dropped = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return false;
    auto &last = last_waveform_id_[{sensor.id, role}];
    if (last == batch->id) return false;
    if (!can_enqueue_locked(*estimated)) {
      reject_queue_full_locked();
      dropped = true;
    } else {
      last = batch->id;
      push_task_locked(QueuedTask{
          *estimated,
          DeferredWaveformBatch{sensor, role, std::move(batch), now_us}});
    }
  }
  if (dropped) log_warn("storage", "入库队列拒绝超限波形批次：" + sensor.id);
  return !dropped;
}

bool StorageIngestor::record_waveform(const SensorConfig &sensor, DeviceRole role,
                                      const WaveformBatch &batch) {
  return record_waveform(sensor, role, std::make_shared<WaveformBatch>(batch));
}

StorageLedger StorageIngestor::ledger() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return ledger_;
}

std::optional<PreparedStorageBatch> StorageIngestor::materialize_task(QueuedTask &task) {
  if (auto *prepared = std::get_if<PreparedStorageBatch>(&task.payload))
    return std::move(*prepared);
  if (auto *feat = std::get_if<DeferredFeatureBatch>(&task.payload))
    return map_feature_observation(feat->sensor, feat->feature, feat->device_generation,
                                   feat->batch_token, feat->manual_capture, feat->created_at_us);
  const auto &wf = std::get<DeferredWaveformBatch>(task.payload);
  if (!wf.batch) return std::nullopt;
  return map_waveform_batch(wf.sensor, wf.role, *wf.batch, wf.created_at_us);
}

void StorageIngestor::run_writer() {
  for (;;) {
    QueuedTask current;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      queue_cv_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
      if (queue_.empty() && stopping_) {
        idle_cv_.notify_all();
        return;
      }
      current = std::move(queue_.front());
      queue_.pop_front();
      queued_bytes_ = queued_bytes_ >= current.estimated_bytes ?
          (queued_bytes_ - current.estimated_bytes) : 0u;
      writer_busy_ = true;
      ledger_.queued_batches = queue_.size();
      ledger_.queued_bytes = queued_bytes_;
    }

    if (auto prepared = materialize_task(current)) {
      commit_batch(*prepared);
    } else {
      std::lock_guard<std::mutex> lock(mutex_);
      ++ledger_.failed_batches;
      ledger_.last_error = Error{"storage_mapping_failed", "后台编码入库批次失败"};
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      writer_busy_ = false;
      if (queue_.empty()) idle_cv_.notify_all();
    }
  }
}

void StorageIngestor::commit_batch(const PreparedStorageBatch &batch) {
  constexpr unsigned max_attempts = 5;
  for (unsigned attempt = 0; attempt < max_attempts; ++attempt) {
    try {
      std::lock_guard<std::mutex> wlock(writer_mutex_);
      if (attempt > 0) {
        if (const auto receipt = writer_store_->get_batch_receipt(batch.key)) {
          std::lock_guard<std::mutex> lock(mutex_);
          ++ledger_.committed_batches;
          ++ledger_.replayed_batches;
          ledger_.inserted_records += receipt->records.inserted;
          ledger_.duplicate_records += receipt->records.duplicates;
          return;
        }
      }
      const auto res = writer_store_->append_batch(batch.key, batch.records);
      std::lock_guard<std::mutex> lock(mutex_);
      ++ledger_.committed_batches;
      if (res.replayed) ++ledger_.replayed_batches;
      ledger_.inserted_records += res.receipt.records.inserted;
      ledger_.duplicate_records += res.receipt.records.duplicates;
      return;
    } catch (const edgesense::replay::Error &err) {
      if (err.code() == edgesense::replay::ErrorCode::busy && attempt + 1 < max_attempts) {
        {
          std::lock_guard<std::mutex> lock(mutex_);
          ++ledger_.busy_retries;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{25u * (1u << attempt)});
        continue;
      }
      const auto mapped = map_replay_error(err);
      {
        std::lock_guard<std::mutex> lock(mutex_);
        ++ledger_.failed_batches;
        ledger_.last_error = mapped;
      }
      log_error("storage", "批次落库失败（" + batch.key.id + "）：" + mapped.message);
      return;
    } catch (const std::exception &err) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        ++ledger_.failed_batches;
        ledger_.last_error = Error{"storage_write_failed", err.what()};
      }
      log_error("storage", std::string("批次落库异常（") + batch.key.id + "）：" + err.what());
      return;
    }
  }
}

Result<edgesense::replay::MaintenanceResult> StorageIngestor::maintain_now() {
  try {
    std::lock_guard<std::mutex> mlock(maintenance_mutex_);
    auto maint = maintenance_store_->maintain(utc_now_us());
    (void)maintenance_store_->refresh_aggregates(10000);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ++ledger_.maintenance_runs;
      ledger_.records_deleted += maint.records_deleted;
      ledger_.events_deleted += maint.events_deleted;
      ledger_.receipts_deleted += maint.receipts_deleted;
    }
    return {std::move(maint), std::nullopt};
  } catch (const edgesense::replay::Error &err) {
    const auto mapped = map_replay_error(err);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ledger_.last_error = mapped;
    }
    log_warn("storage", "保留期维护失败：" + mapped.message);
    return failure<edgesense::replay::MaintenanceResult>(mapped);
  } catch (const std::exception &err) {
    log_warn("storage", std::string("保留期维护异常：") + err.what());
    return failure<edgesense::replay::MaintenanceResult>("storage_maintenance_failed", err.what());
  }
}

void StorageIngestor::run_maintenance() {
  const auto interval = std::chrono::seconds{std::max(1, config_.maintenance_interval_seconds)};
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      if (maintenance_cv_.wait_for(lock, interval, [&] { return stopping_; }))
        return;
    }
    (void)maintain_now();
  }
}

} // namespace edgesense
