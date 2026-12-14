#include "storage/storage.hpp"
#include <edgesense_replay/signal.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <unistd.h>

using namespace edgesense;
namespace fs = std::filesystem;

namespace {
int checks = 0;
void check(bool condition, const char *message) {
  if (!condition) throw std::runtime_error(message);
  ++checks;
}

struct TempDir {
  fs::path root;
  TempDir() {
    char pattern[] = "/tmp/edgesense-storage-tests-XXXXXX";
    const auto dir = ::mkdtemp(pattern);
    if (!dir) throw std::runtime_error("mkdtemp failed");
    root = dir;
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};

FeatureObservation make_sample_feature(double temp_c, std::uint64_t age_ms,
                                       std::chrono::steady_clock::time_point observed_steady,
                                       std::int64_t sample_utc_us) {
  FeatureObservation feat;
  feat.sample_age_ms = age_ms;
  feat.age_observed_at = observed_steady;
  feat.estimated_sample_at = "2026-11-25T13:00:00Z";
  feat.estimated_sample_utc_us = sample_utc_us;
  AcquisitionState st;
  st.connection = "ready";
  st.route = "feature";
  st.requested_mode = "feature";
  st.applied_mode = "feature";
  st.config_version = 1;
  st.applied_config_version = 1;
  st.feature_valid = true;
  feat.report.route = DeviceRole::feature;
  feat.report.kind = OperationKind::observation;
  feat.report.started_at = "2026-11-25T13:00:00Z";
  feat.report.after_state = AcquisitionSnapshot{st, "2026-11-25T13:00:00Z"};
  finish_operation(feat.report);

  Measurement temp;
  temp.raw = static_cast<std::int64_t>(temp_c * 100.0);
  temp.scale = 10.0;
  temp.offset = 0.0;
  temp.quantity = Quantity{temp_c * 1000.0, Unit::milli_celsius, temp_c, Unit::celsius};
  feat.measurements["temp"] = temp;

  Measurement zero_vel;
  zero_vel.raw = 0;
  zero_vel.scale = 0.00001;
  zero_vel.offset = 0.0;
  zero_vel.quantity = Quantity{0.0, Unit::velocity, 0.0, Unit::millimetres_per_second};
  feat.measurements["velocity_x_rms"] = zero_vel;

  Measurement unconfirmed;
  unconfirmed.raw = 4500;
  unconfirmed.scale = 0.01;
  unconfirmed.error = Error{"unit_unconfirmed", "unconfirmed"};
  feat.measurements["count0_sound_rms_db"] = unconfirmed;
  return feat;
}

void mapper_and_signal_view_tests() {
  SensorConfig sensor{"sensor-1", "Pump-1", "RS485-1", "xyzs", "serial0-0", "cfg-abc"};
  const auto steady_t0 = std::chrono::steady_clock::now();
  const auto feat = make_sample_feature(26.5, 10, steady_t0, 1769644800000000LL);
  const auto mapped_feat = map_feature_observation(sensor, feat, "gen-1", "tok-1", false, 1769644800010000LL);
  check(mapped_feat && mapped_feat->records.size() == 2,
        "confirmed scalar channels (including valid 0) were not mapped or unconfirmed channel leaked");

  WaveformBatch vib;
  vib.id = "auto-raw-1";
  vib.revision = "cfg-abc";
  vib.device_generation = "gen-1";
  vib.source_clock = "realtime";
  vib.first_iio_timestamp_ns = 1769644810000000000LL;
  vib.last_iio_timestamp_ns = 1769644810767000000LL;
  vib.quality.id = 7;
  vib.quality.source = 1;
  vib.quality.packets = 16;
  vib.quality.expected_samples = vib.quality.published_samples = 1024;
  vib.quality.sampling_rate_millihz = 1333350;
  auto &vib_payload = vib.samples.emplace<VibrationSamples>();
  vib_payload.scales = {0.004788403, 0.005, 0.01};
  vib_payload.counts.assign(1024, {-1000, 0, 2000});

  const auto mapped_vib = map_waveform_batch(sensor, DeviceRole::raw, vib, 1769644811000000LL);
  check(mapped_vib && mapped_vib->records.size() == 1, "vibration waveform mapping failed");
  const auto &vib_rec = mapped_vib->records.front();
  const replay::SignalView vib_view(vib_rec);
  check(vib_rec.source == "automatic" && vib_rec.sample_rate_hz == 1333.35 &&
        vib_view.kind() == replay::SignalKind::waveform &&
        vib_view.sample_count() == 1024 && vib_view.channel_count() == 3 &&
        vib_view.time_anchor() == replay::SignalTimeAnchor::host_receive &&
        vib_view.clock_info().domain == replay::SignalClockDomain::host_receive &&
        vib_view.clock_info().rate_source == replay::SignalRateSource::nominal &&
        !vib_view.clock_info().synchronized &&
        vib_rec.timestamp + vib_rec.duration_us == 1769644810767000LL &&
        *vib_view.raw_integer(0, 0) == -1000 &&
        std::abs(*vib_view.calibrated_value(0, 2) - 20.0) < 1e-9 &&
        vib_view.calibration(0).unit == "m/s²",
        "Replay SignalView could not decode or anchor mapped 3-axis vibration block");

  WaveformBatch snd;
  snd.id = "manual-snd-2";
  snd.operation_id = "op-snd-2";
  snd.revision = "cfg-abc";
  snd.device_generation = "gen-1";
  snd.source_clock = "monotonic";
  snd.completed_utc_us = 1769644820000000LL;
  snd.quality.id = 8;
  snd.quality.source = 2;
  snd.quality.packets = 64;
  snd.quality.expected_samples = snd.quality.published_samples = 4096;
  snd.quality.sampling_rate_millihz = 16000000;
  auto &snd_payload = snd.samples.emplace<SoundSamples>(4096, 42);
  snd_payload.front() = std::numeric_limits<std::int32_t>::min();
  snd_payload.back() = std::numeric_limits<std::int32_t>::max();

  const auto mapped_snd = map_waveform_batch(sensor, DeviceRole::sound, snd, 1769644820000000LL);
  check(mapped_snd && mapped_snd->records.size() == 1, "sound waveform mapping failed");
  const auto &snd_rec = mapped_snd->records.front();
  const replay::SignalView snd_view(snd_rec);
  check(snd_rec.source == "manual" && snd_rec.sample_rate_hz == 16000.0 &&
        snd_view.sample_count() == 4096 && snd_view.channel_count() == 1 &&
        snd_view.time_anchor() == replay::SignalTimeAnchor::host_receive &&
        snd_view.clock_info().rate_source == replay::SignalRateSource::nominal &&
        !snd_view.clock_info().synchronized &&
        *snd_view.raw_integer(0, 0) == std::numeric_limits<std::int32_t>::min() &&
        *snd_view.raw_integer(4095, 0) == std::numeric_limits<std::int32_t>::max(),
        "Replay SignalView could not preserve full int32 PCM dynamic range");
}

void storage_service_end_to_end_tests() {
  TempDir temp;
  StorageConfig cfg;
  cfg.enabled = true;
  cfg.directory = temp.root / "history";
  cfg.export_directory = temp.root / "exports";
  cfg.min_free_bytes = 0;
  cfg.maintenance_interval_seconds = 60;

  SensorConfig sensor{"sensor-1", "Pump-1", "RS485-1", "xyzs", "serial0-0", "cfg-abc"};
  StorageService storage(cfg);
  storage.start();

  const auto steady_t0 = std::chrono::steady_clock::now();
  const std::int64_t base_us = 1769644800000000LL;
  // 同一硬件特征帧（age 与观察单调时间同步增长）只应入库一次。
  check(storage.record_periodic_feature(sensor, make_sample_feature(25.0, 10, steady_t0, base_us), "gen-1"),
        "initial periodic feature was not enqueued");
  check(!storage.record_periodic_feature(
            sensor, make_sample_feature(25.0, 1010, steady_t0 + std::chrono::milliseconds{1000}, base_us), "gen-1"),
        "unchanged cached feature sample was duplicated");
  // 新一轮硬件采样（age 重新归零）与手动单次刷新都应正常入库。
  check(storage.record_periodic_feature(
            sensor, make_sample_feature(27.0, 5, steady_t0 + std::chrono::milliseconds{2000}, base_us + 2000000LL), "gen-1"),
        "new periodic feature sample was skipped");
  check(storage.record_manual_feature(
            sensor, make_sample_feature(28.5, 2, steady_t0 + std::chrono::milliseconds{2500}, base_us + 2500000LL),
            "gen-1", "feat-op-1"),
        "manual feature capture was not enqueued");

  WaveformBatch vib;
  vib.id = "raw-batch-1";
  vib.revision = "cfg-abc";
  vib.device_generation = "gen-1";
  vib.source_clock = "realtime";
  vib.first_iio_timestamp_ns = (base_us + 1000000LL) * 1000LL;
  vib.last_iio_timestamp_ns = vib.first_iio_timestamp_ns + 1023000000LL;
  vib.quality.id = 1;
  vib.quality.source = 1;
  vib.quality.packets = 16;
  vib.quality.expected_samples = vib.quality.published_samples = 1024;
  vib.quality.sampling_rate_millihz = 1000000;
  auto &vp = vib.samples.emplace<VibrationSamples>();
  vp.scales = {0.01, 0.01, 0.01};
  vp.counts.assign(1024, {-200, 100, 300});
  const auto batch = std::make_shared<const WaveformBatch>(std::move(vib));
  check(storage.record_waveform(sensor, DeviceRole::raw, batch), "vibration batch not enqueued");
  check(!storage.record_waveform(sensor, DeviceRole::raw, batch), "duplicate waveform batch id was re-enqueued");

  check(storage.flush(), "storage queue did not flush in time");
  const auto st = storage.status();
  check(st && st.data->ledger.committed_batches == 4 && st.data->ledger.inserted_records == 7 &&
        st.data->ledger.queued_batches == 0 && st.data->ledger.queued_bytes == 0 &&
        st.data->batch_state.stored_receipts == 4,
        "storage ledger or batch receipt count mismatch");

  const auto summaries = storage.list_series_summaries();
  check(summaries && summaries.data->items.size() == 3, "expected temp, velocity_x_rms, and vibration_waveform series");

  replay::SeriesQuery plot_q{{base_us, base_us + 5000000LL}, {"sensor-1", "vibration_waveform", "count", 0}, true};
  replay::MultiPlotOptions plot_opts;
  plot_opts.apply_calibration = true;
  const auto plot = storage.plot_series(plot_q, {"x", "y", "z"}, 16, plot_opts);
  check(plot && plot.data->channels.size() == 3 && plot.data->samples_visited == 1024 &&
        plot.data->channels[2].unit == "m/s²",
        "calibrated multi-channel waveform plot failed");

  // 显式诊断事件生命周期：未评估 → 预警 → 确认 → 撤销后恢复未评估。
  const auto before_ev = storage.query_assessed({base_us, base_us + 5000000LL, {"sensor-1"}, {"temp"}});
  check(before_ev && before_ev.data->items.size() == 3 &&
        before_ev.data->items.front().assessment.assessment == replay::Assessment::unassessed,
        "records without events were not unassessed");

  replay::Event ev;
  ev.id = "ev-temp-1";
  ev.sensor_id = "sensor-1";
  ev.data_type = "temp";
  ev.start = base_us + 1500000LL;
  ev.end = base_us + 3000000LL;
  ev.assessment = replay::Assessment::warning;
  ev.severity = replay::Severity::warning;
  ev.event_type = "thermal.high";
  ev.description = "Elevated bearing temperature";
  ev.source = "rule-engine";
  const auto created = storage.create_event(ev, {"req-ev-1", base_us + 3000000LL, "operator", "threshold"});
  check(created && created.data->revision.event.revision == 1, "event creation failed");
  const auto confirmed = storage.set_event_confirmation(
      "ev-temp-1", 1, true, "checked", {"req-ev-2", base_us + 3100000LL, "operator", "ack"});
  check(confirmed && confirmed.data->revision.confirmed, "event confirmation failed");

  const auto drill = storage.event_data_assessed("ev-temp-1");
  check(drill && !drill.data->items.empty(), "event evidence drill-down returned empty");

  // 导出独立 v3 切片并用 Store::open_offline() 验证离线分析兼容性。
  fs::create_directories(cfg.export_directory);
  replay::SliceRequest slice_req;
  slice_req.query = {base_us, base_us + 5000000LL, {"sensor-1"}, {}};
  slice_req.output_file = cfg.export_directory / "case-1.db";
  const auto slice = storage.export_slice(slice_req);
  check(slice && slice.data->records_exported == 7 && slice.data->events_exported == 1,
        "slice export counts mismatch");
  auto offline = replay::Store::open_offline(slice.data->output_file);
  check(offline->list_series_summaries().items.size() == 3, "offline opened slice lost series catalog");

#if REPLAY_HAS_BACKUP
  const auto backup = storage.create_backup(cfg.export_directory / "backup-1");
  check(backup && backup.data->verified && backup.data->info.database.records == 7,
        "online backup creation/verification failed");
  check(storage.verify_backup(cfg.export_directory / "backup-1").data.has_value(),
        "independent backup verification failed");
#endif

  const auto revoked = storage.revoke_event("ev-temp-1", 2, {"req-ev-3", base_us + 3200000LL, "operator", "clear"});
  check(revoked && revoked.data->revision.revoked, "event revocation failed");
  const auto after_revoke = storage.query_assessed({base_us, base_us + 5000000LL, {"sensor-1"}, {"temp"}});
  check(after_revoke && after_revoke.data->items.back().assessment.assessment == replay::Assessment::unassessed,
        "revoked event still tainted record assessment");

  check(storage.maintain_now().data.has_value(), "manual maintenance run failed");
  storage.stop();

  // 验证空队列下 maxQueueBytes 同样严格拦截单批超限的 32768 点三轴振动波形（约 192 KiB > 64 KiB）。
  StorageConfig small_queue_cfg;
  small_queue_cfg.enabled = true;
  small_queue_cfg.directory = temp.root / "small-queue-history";
  small_queue_cfg.min_free_bytes = 0;
  small_queue_cfg.max_queue_bytes = 65536;
  StorageService small_storage(small_queue_cfg);
  small_storage.start();

  auto huge_vib = std::make_shared<WaveformBatch>();
  huge_vib->id = "oversized-vib-32k";
  huge_vib->revision = "cfg-abc";
  huge_vib->device_generation = "gen-1";
  huge_vib->source_clock = "monotonic";
  huge_vib->quality.id = 99;
  huge_vib->quality.source = 1;
  huge_vib->quality.packets = 512;
  huge_vib->quality.expected_samples = huge_vib->quality.published_samples = 32768;
  huge_vib->quality.sampling_rate_millihz = 26667000;
  auto &huge_payload = huge_vib->samples.emplace<VibrationSamples>();
  huge_payload.scales = {0.01, 0.01, 0.01};
  huge_payload.counts.assign(32768, {1, 2, 3});

  check(!small_storage.record_waveform(sensor, DeviceRole::raw, huge_vib),
        "empty queue allowed a 192 KiB vibration batch past a 64 KiB maxQueueBytes cap");
  const auto small_st = small_storage.status();
  check(small_st && small_st.data->ledger.dropped_batches == 1 &&
        small_st.data->ledger.enqueued_batches == 0 &&
        small_st.data->ledger.last_error &&
        small_st.data->ledger.last_error->code == "storage_queue_full",
        "oversized batch rejection was not accounted in StorageLedger");
  small_storage.stop();
}
} // namespace

int main() {
  try {
    mapper_and_signal_view_tests();
    storage_service_end_to_end_tests();
    std::cout << checks << " Replay storage integration checks passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
