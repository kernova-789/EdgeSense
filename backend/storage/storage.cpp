#include "storage/storage.hpp"

namespace edgesense {

namespace {

template <typename Fn>
auto guard_replay_call(Fn &&fn) -> Result<decltype(fn())> {
  using T = decltype(fn());
  try {
    return {fn(), std::nullopt};
  } catch (const edgesense::replay::Error &err) {
    return failure<T>(map_replay_error(err));
  } catch (const std::exception &err) {
    return failure<T>("storage_failed", err.what());
  }
}

} // namespace

StorageService::StorageService(StorageConfig config)
    : config_(config), ingestor_(config) {
  const auto ro_cfg = make_replay_config(config_, edgesense::replay::OpenMode::read_only);
  for (auto &slot : readers_) {
    slot.store = std::make_unique<edgesense::replay::Store>(ro_cfg);
  }
  export_reader_store_ = std::make_unique<edgesense::replay::Store>(ro_cfg);
}

StorageService::~StorageService() { stop(); }

void StorageService::start() { ingestor_.start(); }
void StorageService::stop() { ingestor_.stop(); }
bool StorageService::flush(std::chrono::milliseconds timeout) { return ingestor_.flush(timeout); }

bool StorageService::record_periodic_feature(const SensorConfig &sensor,
                                             const FeatureObservation &feature,
                                             const std::string &device_generation) {
  return ingestor_.record_periodic_feature(sensor, feature, device_generation);
}

bool StorageService::record_manual_feature(const SensorConfig &sensor,
                                           const FeatureObservation &feature,
                                           const std::string &device_generation,
                                           const std::string &operation_id) {
  return ingestor_.record_manual_feature(sensor, feature, device_generation, operation_id);
}

bool StorageService::record_waveform(const SensorConfig &sensor, DeviceRole role,
                                     std::shared_ptr<const WaveformBatch> batch) {
  return ingestor_.record_waveform(sensor, role, std::move(batch));
}

bool StorageService::record_waveform(const SensorConfig &sensor, DeviceRole role,
                                     const WaveformBatch &batch) {
  return ingestor_.record_waveform(sensor, role, batch);
}

Result<StorageStatus> StorageService::status() const {
  return guard_replay_call([&] {
    StorageStatus st;
    st.config = config_;
    st.ledger = ingestor_.ledger();
    with_reader([&](edgesense::replay::Store &reader) {
      st.space = reader.storage_space();
      st.batch_state = reader.batch_state();
    });
    return st;
  });
}

Result<edgesense::replay::SeriesSummaryPage> StorageService::list_series_summaries(
    std::size_t limit,
    std::optional<edgesense::replay::SeriesCursor> cursor,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.list_series_summaries(limit, std::move(cursor), std::move(snapshot));
    });
  });
}

Result<edgesense::replay::Page<edgesense::replay::AssessedRecord>> StorageService::query_assessed(
    const edgesense::replay::Query &query,
    std::size_t limit,
    std::optional<edgesense::replay::Cursor> cursor,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.query_assessed(query, limit, std::move(cursor), std::move(snapshot));
    });
  });
}

Result<edgesense::replay::MultiChannelPlotWindow> StorageService::plot_series(
    const edgesense::replay::SeriesQuery &query,
    const std::vector<std::string> &channels,
    std::size_t buckets,
    const edgesense::replay::MultiPlotOptions &options,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return edgesense::replay::plot_signals(
          reader, query, channels, buckets, std::move(snapshot), options);
    });
  });
}

Result<edgesense::replay::GlobalOverview> StorageService::global_overview(
    const edgesense::replay::StatsRequest &request,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.global_overview(request, std::move(snapshot));
    });
  });
}

Result<edgesense::replay::EventSearchPage> StorageService::search_events(
    const edgesense::replay::EventSearchQuery &query,
    std::size_t limit,
    std::optional<std::string> cursor,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.search_events(query, limit, std::move(cursor), std::move(snapshot));
    });
  });
}

Result<edgesense::replay::EventSearchSummary> StorageService::summarize_events(
    const edgesense::replay::EventSearchQuery &query,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.summarize_events(query, std::move(snapshot));
    });
  });
}

Result<edgesense::replay::EventRevision> StorageService::get_event(
    const std::string &id,
    std::optional<std::int64_t> revision) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.get_event(id, revision);
    });
  });
}

Result<edgesense::replay::Page<edgesense::replay::AssessedRecord>> StorageService::event_data_assessed(
    const std::string &id,
    std::size_t limit,
    std::optional<edgesense::replay::Cursor> cursor,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    return with_reader([&](edgesense::replay::Store &reader) {
      return reader.event_data_assessed(id, limit, std::move(cursor), std::move(snapshot));
    });
  });
}

Result<edgesense::replay::EventMutationResult> StorageService::create_event(
    const edgesense::replay::Event &event,
    const edgesense::replay::EventOperation &operation) {
  return guard_replay_call([&] {
    return ingestor_.with_writer([&](edgesense::replay::Store &store) {
      return store.create_event(event, operation);
    });
  });
}

Result<edgesense::replay::EventMutationResult> StorageService::revise_event(
    const edgesense::replay::Event &event,
    std::int64_t expected_revision,
    const edgesense::replay::EventOperation &operation) {
  return guard_replay_call([&] {
    return ingestor_.with_writer([&](edgesense::replay::Store &store) {
      return store.revise_event(event, expected_revision, operation);
    });
  });
}

Result<edgesense::replay::EventMutationResult> StorageService::revoke_event(
    const std::string &id,
    std::int64_t expected_revision,
    const edgesense::replay::EventOperation &operation) {
  return guard_replay_call([&] {
    return ingestor_.with_writer([&](edgesense::replay::Store &store) {
      return store.revoke_event(id, expected_revision, operation);
    });
  });
}

Result<edgesense::replay::EventMutationResult> StorageService::set_event_confirmation(
    const std::string &id,
    std::int64_t expected_revision,
    bool confirmed,
    const std::string &note,
    const edgesense::replay::EventOperation &operation) {
  return guard_replay_call([&] {
    return ingestor_.with_writer([&](edgesense::replay::Store &store) {
      return store.set_event_confirmation(id, expected_revision, confirmed, note, operation);
    });
  });
}

Result<edgesense::replay::EventMutationResult> StorageService::note_event(
    const std::string &id,
    std::int64_t expected_revision,
    const std::string &note,
    const edgesense::replay::EventOperation &operation) {
  return guard_replay_call([&] {
    return ingestor_.with_writer([&](edgesense::replay::Store &store) {
      return store.note_event(id, expected_revision, note, operation);
    });
  });
}

Result<edgesense::replay::SliceResult> StorageService::export_slice(
    const edgesense::replay::SliceRequest &request,
    std::optional<edgesense::replay::Snapshot> snapshot) const {
  return guard_replay_call([&] {
    std::lock_guard<std::mutex> lock(export_mutex_);
    return edgesense::replay::export_slice(*export_reader_store_, request, std::move(snapshot));
  });
}

Result<edgesense::replay::MaintenanceResult> StorageService::maintain_now() {
  return ingestor_.maintain_now();
}

#if REPLAY_HAS_BACKUP
Result<edgesense::replay::BackupResult> StorageService::create_backup(
    const std::filesystem::path &target_directory) const {
  return guard_replay_call([&] {
    std::lock_guard<std::mutex> lock(export_mutex_);
    edgesense::replay::BackupControl ctrl;
    ctrl.min_free_bytes = config_.min_free_bytes;
    return edgesense::replay::create_backup(config_.directory, target_directory, ctrl);
  });
}

Result<edgesense::replay::BackupResult> StorageService::verify_backup(
    const std::filesystem::path &backup_directory) const {
  return guard_replay_call([&] {
    return edgesense::replay::verify_backup(backup_directory);
  });
}
#endif

} // namespace edgesense
