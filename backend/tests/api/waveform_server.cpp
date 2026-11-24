// Test-only HTTP host. Production main never installs this synthetic executor.
#include "common/support.hpp"
#include "api/server.hpp"
#include "collector/collector.hpp"

#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>

namespace {
std::atomic<bool> stopped{false};
void request_shutdown(int) { stopped.store(true, std::memory_order_relaxed); }
}

int main(int argc, char **argv) {
  try {
    if (argc != 3 || std::string(argv[1]) != "--config") return 2;
    auto config = edgesense::load_config(argv[2]);
    auto counters = std::make_shared<std::vector<std::atomic<int>>>(config.collection.sensors.size());
    for (auto &counter : *counters) counter.store(0);
    edgesense::Collector collector(std::move(config.collection),
        // 下方 operation_id 为真实队列分配的任务 ID，如 "sound-1a2b3c4d-1"；仅样本与批次前缀由本测试执行器模拟。
        [counters](std::size_t index, const edgesense::DeviceOperation &task,
                   const std::atomic<bool> &stopping, const edgesense::CaptureDeadlineObserver &on_deadline) {
          const auto &request = task.request;
          const auto &operation_id = task.id;
          const auto sequence = ++counters->at(index);
          const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{1};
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
        });
    std::signal(SIGINT, request_shutdown);
    std::signal(SIGTERM, request_shutdown);
    collector.start();
    const bool served = edgesense::serve_http(collector, config.http, stopped);
    collector.stop();
    return served ? 0 : 1;
  } catch (const std::exception &error) {
    std::cerr << "waveform test server: " << error.what() << '\n';
    return 1;
  }
}
