// Test-only HTTP host. Production main never installs these synthetic executors.
#include "common/support.hpp"
#include "api/server.hpp"
#include "collector/collector.hpp"
#include "sensor/sensor.hpp"
#include "sensor/catalog/catalog.hpp"
#include "storage/storage.hpp"

#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

namespace {
std::atomic<bool> stopped{false};
void request_shutdown(int) { stopped.store(true, std::memory_order_relaxed); }

void write_fixture_file(const std::filesystem::path &path, const std::string &text) {
  std::filesystem::create_directories(path.parent_path());
  const auto temp = path.parent_path() / (path.filename().string() + ".tmp");
  {
    std::ofstream out(temp);
    out << text << '\n';
  }
  std::filesystem::rename(temp, path);
}
} // namespace

int main(int argc, char **argv) {
  try {
    if (argc != 3 || std::string(argv[1]) != "--config") return 2;
    auto config = edgesense::load_config(argv[2]);
    const auto collection_copy = config.collection;
    const bool full_synthetic = config.collection.enable_configuration ||
                                config.collection.enable_feature_capture;

    auto counters = std::make_shared<std::vector<std::atomic<int>>>(config.collection.sensors.size());
    for (auto &counter : *counters) counter.store(0);
    auto config_versions = std::make_shared<std::vector<std::atomic<std::uint64_t>>>(config.collection.sensors.size());
    for (auto &ver : *config_versions) ver.store(10);

    // 下方 operation_id 为真实队列分配的任务 ID，如 "sound-1a2b3c4d-1"；仅样本与批次前缀由本测试执行器模拟。
    auto waveform_executor = [counters](std::size_t index, const edgesense::DeviceOperation &task,
                                        const std::atomic<bool> &stopping,
                                        const edgesense::CaptureDeadlineObserver &on_deadline) {
      const auto &request = task.request;
      const auto &operation_id = task.id;
      const auto sequence = ++counters->at(index);
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{250};
      on_deadline(deadline + std::chrono::seconds{2});
      while (std::chrono::steady_clock::now() < deadline && !stopping)
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
      edgesense::WaveformCaptureOutcome outcome;
      if (stopping) {
        outcome.report.error = edgesense::Error{"capture_stopped", "test executor stopped"};
        return outcome;
      }
      auto batch = std::make_shared<edgesense::WaveformBatch>();
      batch->id = "synthetic-" + operation_id;
      batch->operation_id = operation_id;
      batch->revision = request.expected_revision;
      batch->device_generation = request.expected_device_generation;
      batch->completed_at = edgesense::utc_now();
      batch->source_clock = "monotonic";
      batch->source = edgesense::WaveformSource::manual;
      const bool raw = task.report.route == edgesense::DeviceRole::raw;
      const auto count = raw ? (request.requested_value == "default" ? 1024 :
          static_cast<unsigned>(*edgesense::parse_integer(request.requested_value).data)) : 4096;
      if (raw) {
        auto &samples = batch->samples.emplace<edgesense::VibrationSamples>();
        samples.scales = {0.004788403, 0.004788403, 0.004788403};
        samples.counts.assign(count, {-32768, 12, 32767});
      } else {
        auto &samples = batch->samples.emplace<edgesense::SoundSamples>(count, sequence);
        samples.front() = -2147483647 - 1;
        samples.back() = 2147483647;
      }
      batch->first_iio_timestamp_ns = 900000000000000001LL;
      batch->last_iio_timestamp_ns = batch->first_iio_timestamp_ns;
      batch->quality.packets = count / 64;
      batch->quality.id = sequence;
      batch->quality.source = 2;
      batch->quality.expected_samples = batch->quality.published_samples = count;
      batch->quality.sampling_rate_millihz = raw ? 1333350 : 16000000;
      batch->sample_rate_hz = batch->quality.sampling_rate_millihz / 1000.0;
      outcome.batch = std::move(batch);
      outcome.report.route = task.report.route;
      outcome.report.kind = edgesense::OperationKind::batch_capture;
      outcome.report.started_at = edgesense::utc_now();
      edgesense::finish_operation(outcome.report);
      return outcome;
    };

    edgesense::Collector::Executors executors;
    executors.waveform = std::move(waveform_executor);

    if (full_synthetic) {
      executors.feature = [collection_copy](std::size_t index, const edgesense::DeviceOperation &,
                                            const std::atomic<bool> &stopping,
                                            const edgesense::CaptureDeadlineObserver &on_deadline) {
        on_deadline(std::chrono::steady_clock::now() + std::chrono::seconds{5});
        edgesense::FeatureCaptureOutcome outcome;
        if (stopping.load()) {
          outcome.report.error = edgesense::Error{"service_stopping", "stopped"};
          return outcome;
        }
        const auto discovered = edgesense::discover_devices(collection_copy.iio_root);
        const auto selected = discovered ?
            edgesense::select_device(*discovered.data, collection_copy.sensors.at(index)) :
            edgesense::failure<edgesense::DeviceMapping>(*discovered.error);
        if (!selected) {
          outcome.report.error = selected.error;
          return outcome;
        }
        const auto &feature_dir = selected.data->feature_path;
        write_fixture_file(feature_dir / "in_temp_raw", "2950");
        write_fixture_file(feature_dir / "sensor_sample_age_ms", "0");
        if (const auto status = edgesense::read_text_file(feature_dir / "sensor_acquisition_status")) {
          auto updated = *status.data;
          const auto pos = updated.find("feature_valid=0");
          if (pos != std::string::npos) updated.replace(pos, 15, "feature_valid=1");
          write_fixture_file(feature_dir / "sensor_acquisition_status", updated);
        }
        auto obs = edgesense::SensorObserver{}.observe(collection_copy.iio_root,
                                                       collection_copy.sensors.at(index),
                                                       collection_copy.stale_after_ms);
        outcome.report = obs.feature.report;
        outcome.report.kind = edgesense::OperationKind::feature_capture;
        edgesense::finish_operation(outcome.report);
        obs.feature.report = outcome.report;
        outcome.feature = std::move(obs.feature);
        return outcome;
      };

      executors.configuration = [collection_copy, config_versions](
          std::size_t index, const edgesense::DeviceOperation &,
          const std::map<std::string, std::string> &settings,
          const std::atomic<bool> &stopping,
          const edgesense::CaptureDeadlineObserver &on_deadline) {
        on_deadline(std::chrono::steady_clock::now() + std::chrono::seconds{5});
        edgesense::OperationReport report;
        report.route = edgesense::DeviceRole::feature;
        report.kind = edgesense::OperationKind::configuration;
        report.started_at = edgesense::utc_now();
        if (stopping.load()) {
          report.error = edgesense::Error{"service_stopping", "stopped"};
          edgesense::finish_operation(report);
          return report;
        }
        const auto &sensor = collection_copy.sensors.at(index);
        const auto discovered = edgesense::discover_devices(collection_copy.iio_root);
        const auto selected = discovered ? edgesense::select_device(*discovered.data, sensor) :
            edgesense::failure<edgesense::DeviceMapping>(*discovered.error);
        if (!selected) {
          report.error = selected.error;
          edgesense::finish_operation(report);
          return report;
        }
        const auto &mapping = *selected.data;
        const auto before_obs = edgesense::SensorObserver{}.observe(
            collection_copy.iio_root, sensor, collection_copy.stale_after_ms);
        if (before_obs.acquisition) report.before_state = before_obs.acquisition;

        for (const auto &[key, value] : settings) {
          const auto slash = key.find('/');
          const auto role_name = key.substr(0, slash);
          const auto rel = key.substr(slash + 1);
          const auto &dir = role_name == "raw" ? mapping.raw_path :
                            role_name == "sound" ? mapping.sound_path : mapping.feature_path;
          write_fixture_file(dir / rel, value);
          if (rel == "sensor_sampling_rate_index") {
            const auto idx = static_cast<std::size_t>(*edgesense::parse_integer(value).data);
            std::ostringstream freq;
            freq << edgesense::sampling_frequencies_hz().at(idx);
            write_fixture_file(mapping.feature_path / "sensor_sampling_frequency", freq.str());
          } else if (rel == "sensor_sampling_length_index") {
            const auto idx = static_cast<std::size_t>(*edgesense::parse_integer(value).data);
            write_fixture_file(mapping.feature_path / "sensor_sampling_length",
                               std::to_string(edgesense::sampling_lengths_samples().at(idx)));
          }
        }

        const auto mode_text = edgesense::read_text_file(mapping.feature_path / "sensor_acquisition_mode");
        const std::string mode = mode_text ? *mode_text.data : "feature";
        const std::string route = mode == "off" ? "none" : (mode == "alternating" ? "raw" : mode);
        const std::string idle = mode == "off" ? "off" : (mode == "feature" ? "interval" : "none");
        const auto ver = ++config_versions->at(index);
        write_fixture_file(mapping.feature_path / "sensor_acquisition_status",
            "connection=ready route=" + route + " busy=0 manual_active=0 manual_pending=0 idle_reason=" + idle +
            " requested_mode=" + mode + " applied_mode=" + mode +
            " config_version=" + std::to_string(ver) + " applied_config_version=" + std::to_string(ver) +
            " config_pending=0 feature_valid=1");

        const auto after_obs = edgesense::SensorObserver{}.observe(
            collection_copy.iio_root, sensor, collection_copy.stale_after_ms);
        if (after_obs.acquisition) report.after_state = after_obs.acquisition;
        edgesense::finish_operation(report);
        return report;
      };

      executors.stream = [](std::size_t, edgesense::DeviceRole role,
                            const std::string &revision, const std::string &generation,
                            const std::string &prefix, const std::atomic<bool> &stopping,
                            const std::function<bool()> &keep_running,
                            const std::function<void(std::shared_ptr<const edgesense::WaveformBatch>)> &on_auto,
                            const std::function<void(bool, const std::optional<edgesense::Error> &)> &on_state) {
        on_state(true, std::nullopt);
        std::uint64_t seq = 0;
        const bool raw = role == edgesense::DeviceRole::raw;
        const unsigned count = raw ? 1024u : 4096u;
        while (!stopping.load() && keep_running()) {
          auto batch = std::make_shared<edgesense::WaveformBatch>();
          batch->id = prefix + "-" + std::to_string(++seq);
          batch->revision = revision;
          batch->device_generation = generation;
          batch->completed_at = edgesense::utc_now();
          batch->source_clock = "monotonic";
          batch->source = edgesense::WaveformSource::automatic;
          if (raw) {
            auto &samples = batch->samples.emplace<edgesense::VibrationSamples>();
            samples.scales = {0.004788403, 0.004788403, 0.004788403};
            samples.counts.assign(count, {-100, 20, 100});
          } else {
            batch->samples.emplace<edgesense::SoundSamples>(count, static_cast<std::int32_t>(seq));
          }
          batch->first_iio_timestamp_ns = 800000000000000001LL;
          batch->last_iio_timestamp_ns = batch->first_iio_timestamp_ns;
          batch->quality.packets = count / 64;
          batch->quality.id = seq;
          batch->quality.source = 1;
          batch->quality.expected_samples = batch->quality.published_samples = count;
          batch->quality.sampling_rate_millihz = raw ? 1333350 : 16000000;
          batch->sample_rate_hz = batch->quality.sampling_rate_millihz / 1000.0;
          on_auto(std::move(batch));
          std::this_thread::sleep_for(std::chrono::milliseconds{30});
        }
        on_state(false, std::nullopt);
        edgesense::OperationReport report;
        report.route = role;
        report.kind = edgesense::OperationKind::batch_capture;
        report.started_at = edgesense::utc_now();
        edgesense::finish_operation(report);
        return report;
      };
    }

    std::unique_ptr<edgesense::StorageService> storage;
    if (config.storage.enabled) {
      storage = std::make_unique<edgesense::StorageService>(config.storage);
    }
    edgesense::Collector collector(std::move(config.collection), std::move(executors));
    if (storage) {
      collector.attach_storage(storage.get());
      storage->start();
    }
    std::signal(SIGINT, request_shutdown);
    std::signal(SIGTERM, request_shutdown);
    collector.start();
    const bool served = edgesense::serve_http(collector, config.http, stopped, storage.get());
    collector.stop();
    if (storage) {
      storage->flush(std::chrono::seconds{5});
      storage->stop();
    }
    return served ? 0 : 1;
  } catch (const std::exception &error) {
    std::cerr << "waveform test server: " << error.what() << '\n';
    return 1;
  }
}
