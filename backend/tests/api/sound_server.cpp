// Test-only HTTP host. Production main never installs this synthetic executor.
#include "common/time.hpp"
#include "api/server.hpp"
#include "collector/collector.hpp"
#include "domain/config.hpp"

#include <chrono>
#include <csignal>
#include <iostream>

namespace {
std::atomic<bool> stopped{false};
void request_shutdown(int) { stopped.store(true, std::memory_order_relaxed); }
}

int main(int argc, char **argv) {
  try {
    if (argc != 3 || std::string(argv[1]) != "--config") return 2;
    auto config = edgesense::load_config(argv[2]);
    auto counters = std::make_shared<std::vector<std::atomic<int>>>(config.sensors.size());
    for (auto &counter : *counters) counter.store(0);
    edgesense::Collector collector(std::move(config),
        // 下方 operation_id 为真实队列分配的任务 ID，如 "sound-1a2b3c4d-1"；仅样本与批次前缀由本测试执行器模拟。
        [counters](std::size_t index, const edgesense::SoundOperationRequest &request,
                   const std::string &operation_id, const std::atomic<bool> &stopping) {
          const auto sequence = ++counters->at(index);
          const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{1};
          while (std::chrono::steady_clock::now() < deadline && !stopping)
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
          edgesense::SoundCaptureOutcome outcome;
          if (stopping) {
            outcome.report.error = edgesense::Error{"capture_stopped", "test executor stopped"};
            return outcome;
          }
          auto batch = std::make_shared<edgesense::SoundBatch>();
          batch->id = "synthetic-" + operation_id;
          batch->operation_id = operation_id;
          batch->revision = request.expected_revision;
          batch->device_generation = request.expected_device_generation;
          batch->completed_at = edgesense::utc_now();
          batch->source_clock = "monotonic";
          batch->samples.assign(4096, sequence);
          batch->samples.front() = -2147483647 - 1;
          batch->samples.back() = 2147483647;
          batch->first_iio_timestamp_ns = 900000000000000001LL;
          batch->last_iio_timestamp_ns = 900000000000000001LL;
          batch->quality.packets = 64;
          batch->quality.captures = static_cast<std::uint32_t>(sequence);
          outcome.batch = std::move(batch);
          outcome.report.route = edgesense::DeviceRole::sound;
          outcome.report.kind = edgesense::OperationKind::batch_capture;
          outcome.report.started_at = edgesense::utc_now();
          edgesense::finish_operation(outcome.report);
          return outcome;
        });
    std::signal(SIGINT, request_shutdown);
    std::signal(SIGTERM, request_shutdown);
    collector.start();
    const bool served = edgesense::serve_http(collector, stopped);
    collector.stop();
    return served ? 0 : 1;
  } catch (const std::exception &error) {
    std::cerr << "sound test server: " << error.what() << '\n';
    return 1;
  }
}
