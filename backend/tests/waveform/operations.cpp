#include "collector/collector.hpp"

#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>
#include <iostream>
#include <stdexcept>

using namespace edgesense;
using namespace std::chrono_literals;

namespace {
int checks = 0;
void check(bool condition, const char *message) {
  if (!condition) throw std::runtime_error(message);
  ++checks;
}

template <typename Predicate> void until(Predicate predicate, const char *message) {
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error(message);
    std::this_thread::sleep_for(1ms);
  }
}

namespace fs = std::filesystem;

class Fixture {
public:
  Fixture() {
    char pattern[] = "/tmp/edgesense-runtime-XXXXXX";
    const auto path = ::mkdtemp(pattern);
    if (!path) throw std::runtime_error("mkdtemp");
    root = path;
    config.iio_root = root / "iio";
    fs::create_directory(config.iio_root);
    config.enable_sound_capture = true;
    config.poll_interval_ms = 100;
    config.sensors = {{"one", "first", "RS485-1", "xyzs", "serial0-0"},
                      {"two", "second", "RS485-2", "xyzs", "serial1-0"}};
    for (std::size_t index = 0; index < config.sensors.size(); ++index) {
      const auto parent = root / config.sensors[index].parent;
      const auto feature = parent / ("iio:device" + std::to_string(index * 2));
      const auto sound = parent / ("iio:device" + std::to_string(index * 2 + 1));
      const auto raw = parent / ("iio:device" + std::to_string(10 + index));
      fs::create_directories(feature);
      fs::create_directories(sound / "buffer");
      fs::create_directories(raw / "buffer");
      fs::create_directory_symlink(feature, config.iio_root / feature.filename());
      fs::create_directory_symlink(sound, config.iio_root / sound.filename());
      fs::create_directory_symlink(raw, config.iio_root / raw.filename());
      write(feature / "name", "ssf_mems_xyzs");
      write(sound / "name", "ssf_mems_xyzs_sound");
      write(raw / "name", "ssf_mems_xyzs_raw");
      write(feature / "sensor_online", "1");
      write(sound / "buffer/enable", "0");
      write(raw / "buffer/enable", "0");
      write(raw / "raw_capture_status",
          "active_id=0 id=0 source=0 expected_samples=0 published_samples=0 sampling_rate_millihz=0 "
          "packets=0 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=0 error=0");
      write(feature / "sensor_acquisition_status",
          "connection=ready route=none busy=0 manual_active=0 manual_pending=0 idle_reason=off "
          "requested_mode=off applied_mode=off config_version=1 applied_config_version=1 config_pending=0 feature_valid=0");
      write(sound / "sound_capture_status",
          "active_id=0 id=0 source=0 expected_samples=0 published_samples=0 sampling_rate_millihz=0 "
          "packets=0 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=0 error=0");
    }
  }

  ~Fixture() {
    std::error_code error;
    fs::remove_all(root, error);
  }

  void replace_first_sound_endpoint() {
    const auto endpoint = root / "serial0-0/iio:device1";
    fs::rename(endpoint, root / "retired");
    fs::copy(root / "retired", endpoint, fs::copy_options::recursive);
  }

  void set_first_online(bool online) {
    write(root / "serial0-0/iio:device0/sensor_online", online ? "1" : "0");
  }

  void set_first_baudrate(const std::optional<std::string> &baudrate) {
    const auto path = root / "serial0-0/iio:device0/sensor_baudrate";
    if (baudrate) write(path, *baudrate);
    else fs::remove(path);
  }

  void expose_feature_during_sound() {
    const auto feature = root / "serial0-0/iio:device0";
    const auto sound = root / "serial0-0/iio:device1";
    write(feature / "in_temp_raw", "2500");
    write(feature / "in_temp_scale", "10");
    write(feature / "sensor_sample_age_ms", "0");
    write(feature / "sensor_baudrate", "128000");
    write(sound / "buffer/enable", "1");
    write(sound / "sound_capture_status",
        "active_id=5 id=0 source=0 expected_samples=0 published_samples=0 sampling_rate_millihz=0 "
        "packets=0 sequence_gaps=0 crc_errors=0 frame_errors=0 ignored_bytes=0 elapsed_ms=0 error=0");
    write(feature / "sensor_acquisition_status",
        "connection=ready route=sound busy=1 manual_active=1 manual_pending=0 idle_reason=none "
        "requested_mode=off applied_mode=off config_version=1 applied_config_version=1 config_pending=0 feature_valid=1");
  }

  CollectionConfig config;

private:
  static void write(const fs::path &path, const std::string &text) { std::ofstream(path) << text << '\n'; }
  fs::path root;
};

OperationRequest request(const Collector &collector, const std::string &id, std::size_t index = 0) {
  return {"feature/sensor_sound_capture", "1", collector.config().sensors.at(index).revision,
          collector.observation(index).device_generation, id};
}

// id 是队列传给执行器的任务 ID，如 "sound-1a2b3c4d-1"；本测试使用 "batch-" 前缀模拟成功批次。
WaveformCaptureOutcome success(const DeviceOperation &task) {
  const auto &id = task.id;
  auto batch = std::make_shared<WaveformBatch>();
  batch->id = "batch-" + id;
  batch->operation_id = id;
  batch->device_generation = task.request.expected_device_generation;
  if (task.report.route == DeviceRole::sound) batch->samples.emplace<SoundSamples>();
  WaveformCaptureOutcome outcome;
  outcome.batch = std::move(batch);
  return outcome;
}
// id 填 submit 返回的任务 ID，如 "sound-1a2b3c4d-1"；轮询该任务，不能填 request 的客户端 ID。
DeviceOperation terminal(Collector &operations, std::size_t index, const std::string &id) {
  DeviceOperation result;
  until([&] {
    const auto reply = operations.operation(index, id);
    if (!reply.operation) throw std::runtime_error("accepted operation disappeared");
    result = *reply.operation;
    return result.state == "succeeded" || result.state == "failed";
  }, "operation did not finish");
  return result;
}

void request_boundaries() {
  Fixture fixture;
  std::atomic<int> executed{0};
  Collector operations(fixture.config, [&](auto, const auto &task, const auto &, const auto &) {
    ++executed;
    return success(task);
  });
  operations.collect_once();
  check(operations.submit_operation(0, request(operations, "before-start")).disposition == OperationDisposition::stopped, "stopped queue accepted work");
  operations.collect_once();
  operations.start();
  auto invalid = request(operations, "invalid");
  invalid.attribute_key = "feature/../sensor_sound_capture";
  check(operations.submit_operation(0, invalid).disposition == OperationDisposition::unsupported, "arbitrary path accepted");
  invalid = request(operations, "invalid"); invalid.requested_value = "0";
  check(operations.submit_operation(0, invalid).disposition == OperationDisposition::invalid_request, "invalid trigger value accepted");
  invalid = request(operations, "invalid"); invalid.expected_revision.clear();
  check(operations.submit_operation(0, invalid).disposition == OperationDisposition::invalid_request, "missing revision accepted");
  invalid = request(operations, "invalid"); invalid.expected_device_generation.clear();
  check(operations.submit_operation(0, invalid).disposition == OperationDisposition::invalid_request, "missing generation accepted");
  invalid = request(operations, "bad/request");
  check(operations.submit_operation(0, invalid).disposition == OperationDisposition::invalid_request, "unsafe request id accepted");
  check(operations.submit_operation(2, request(operations, "unknown")).disposition == OperationDisposition::not_found, "unknown sensor accepted");
  check(operations.operation(0, "missing").disposition == OperationDisposition::not_found, "missing operation guessed");
  check(executed == 0, "rejected request reached executor");
}

void independent_serial_queues_and_idempotency() {
  Fixture fixture;
  std::atomic<int> entered[2]{{0}, {0}};
  std::atomic<bool> release[2]{{false}, {false}};
  Collector operations(fixture.config, [&](std::size_t index, const auto &task,
                                            const std::atomic<bool> &stopping, const auto &) {
    ++entered[index];
    while (!release[index] && !stopping) std::this_thread::sleep_for(1ms);
    return success(task);
  });
  operations.collect_once();
  operations.start();
  const auto first = operations.submit_operation(0, request(operations, "once"));
  check(first.operation && first.disposition == OperationDisposition::accepted, "first request not accepted asynchronously");
  until([&] { return entered[0] == 1; }, "first device did not start");
  fixture.expose_feature_during_sound();
  until([&] {
    const auto observation = operations.observation(0);
    return observation.sound.busy && observation.sound.status && observation.sound.status->active_id == 5 &&
        observation.has_ready_features(fixture.config.stale_after_ms) &&
        !observation.sound.capture.unavailable;
  }, "in-flight sound blocked feature observation or its remaining queue slot");
  const auto during_sound = operations.observation(0);
  const auto baudrate = during_sound.properties.find("feature/sensor_baudrate");
  check(baudrate == during_sound.properties.end() || !baudrate->second.text,
        "periodic observation touched a serial setting during the waveform");
  const auto duplicate = operations.submit_operation(0, request(operations, "once"));
  check(duplicate.operation && duplicate.operation->id == first.operation->id,
        "retry created another task");
  auto conflict = request(operations, "once"); conflict.expected_revision = "cfg-other";
  const auto conflict_reply = operations.submit_operation(0, conflict);
  check(conflict_reply.disposition == OperationDisposition::conflict && conflict_reply.error->code == "request_id_conflict",
        "same id with changed parameters not rejected");
  const auto waiting = operations.submit_operation(0, request(operations, "waiting"));
  check(waiting.operation.has_value(), "one waiting task not accepted");
  check(operations.submit_operation(0, request(operations, "overflow")).disposition == OperationDisposition::conflict, "unbounded pending queue");
  const auto other = operations.submit_operation(1, request(operations, "once", 1));
  check(other.operation && other.operation->id != first.operation->id,
        "different sensors shared request id namespace");
  until([&] { return entered[1] == 1; }, "other device blocked behind first device");
  check(operations.operation(1, first.operation->id).disposition == OperationDisposition::not_found, "cross-sensor operation leaked");
  check(operations.observations().at(0).sound.busy && operations.observations().at(1).sound.busy, "busy status lost active tasks");
  fixture.replace_first_sound_endpoint();
  release[0] = true; release[1] = true;
  check(terminal(operations, 0, first.operation->id).state == "failed", "old wave published for replacement");
  const auto stale = terminal(operations, 0, waiting.operation->id);
  check(stale.state == "failed" && stale.report.error && stale.report.error->code == "device_generation_conflict",
        "queued generation was not revalidated");
  check(terminal(operations, 1, other.operation->id).state == "succeeded", "independent task failed");
  check(entered[0] == 1 && entered[1] == 1, "invalid or duplicate task triggered executor");
  const auto after_reconnect = operations.submit_operation(0, first.operation->request);
  check(after_reconnect.operation && after_reconnect.operation->id == first.operation->id && after_reconnect.disposition == OperationDisposition::found,
        "old request retry after reconnect did not return its terminal task");
  check(!operations.observations().at(0).sound.busy, "completed queue remained busy");
}

void recovery_blocks_waiting_and_new_work() {
  Fixture fixture;
  std::atomic<int> calls{0};
  std::atomic<bool> release{false};
  Collector operations(fixture.config, [&](auto, const auto &,
                                            const std::atomic<bool> &stopping, const auto &) {
    ++calls;
    while (!release && !stopping) std::this_thread::sleep_for(1ms);
    WaveformCaptureOutcome outcome;
    outcome.report.error = Error{"cleanup_failed", "cleanup failed"};
    outcome.report.cleanup_required = true;
    return outcome;
  });
  operations.collect_once();
  operations.start();
  const auto first = operations.submit_operation(0, request(operations, "cleanup-fails"));
  until([&] { return calls == 1; }, "cleanup task did not start");
  const auto waiting = operations.submit_operation(0, request(operations, "already-waiting"));
  check(waiting.operation.has_value(), "cleanup test waiting task rejected too early");
  release = true;
  check(terminal(operations, 0, first.operation->id).state == "failed", "cleanup failure reported success");
  const auto blocked = terminal(operations, 0, waiting.operation->id);
  check(blocked.state == "failed" && blocked.report.error && blocked.report.error->code == "cleanup_required",
        "queued task ran after unconfirmed cleanup");
  check(calls == 1, "cleanup-required queue invoked executor again");
  check(operations.observations().at(0).sound.cleanup_required, "cleanup-required state lost");
  const auto rejected = operations.submit_operation(0, request(operations, "new-work"));
  check(rejected.disposition == OperationDisposition::conflict && rejected.error->code == "cleanup_required",
        "new work accepted before cleanup");
}

void mixed_route_serialization_and_cleanup() {
  Fixture fixture;
  fixture.config.enable_raw_capture = true;
  std::atomic<bool> raw_started{false}, raw_finished{false}, finish_raw{false}, expire_raw{false};
  std::atomic<bool> sound_overlapped{false};
  Collector operations(fixture.config, [&](auto, const DeviceOperation &task,
      const std::atomic<bool> &stopping, const CaptureDeadlineObserver &on_deadline) {
    if (task.report.route == DeviceRole::sound) {
      sound_overlapped = !raw_finished;
      return success(task);
    }
    on_deadline(std::chrono::steady_clock::now() + 150s);
    raw_started = true;
    while (!finish_raw && !stopping) {
      if (expire_raw.exchange(false)) on_deadline(std::chrono::steady_clock::now());
      std::this_thread::sleep_for(1ms);
    }
    raw_finished = true;
    WaveformCaptureOutcome failed;
    failed.report.error = Error{"cleanup_failed", "injected raw cleanup failure"};
    failed.report.cleanup_required = true;
    return failed;
  });
  operations.collect_once();
  operations.start();
  auto raw_request = request(operations, "vibration");
  raw_request.attribute_key = "feature/sensor_raw_capture";
  raw_request.requested_value = "32768";
  const auto raw = operations.submit_operation(0, raw_request);
  check(raw.operation && raw.operation->report.route == DeviceRole::raw, "vibration request not accepted");
  until([&] { return raw_started.load(); }, "vibration execution did not start");
  const auto sound = operations.submit_operation(0, request(operations, "sound-queued"));
  check(sound.operation && sound.operation->state == "queued", "sound could not queue behind vibration");
  check(!operations.observation(0).raw.waiting_cleanup && operations.observation(0).sound.busy,
        "route deadline or queued state was lost");
  expire_raw = true;
  until([&] { return operations.observation(0).raw.waiting_cleanup; }, "vibration deadline was ignored");
  check(!operations.observation(0).sound.waiting_cleanup, "vibration timeout marked sound as cleaning up");
  finish_raw = true;
  check(terminal(operations, 0, raw.operation->id).state == "failed", "vibration cleanup failure reported success");
  check(terminal(operations, 0, sound.operation->id).state == "succeeded" && !sound_overlapped,
        "sound overlapped vibration or was blocked by its cleanup result");
  const auto observed = operations.observation(0);
  check(observed.raw.cleanup_required && !observed.sound.cleanup_required && observed.sound.batch,
        "cleanup quarantine leaked between routes");
  raw_request.client_request_id = "blocked-vibration";
  check(operations.submit_operation(0, raw_request).error->code == "cleanup_required", "quarantined vibration accepted new work");
}

void replacement_during_cleanup() {
  Fixture fixture;
  std::atomic<bool> executing{false}, finish{false};
  Collector operations(fixture.config, [&](auto, const auto &, const auto &stopping, const auto &) {
    executing = true;
    while (!finish && !stopping) std::this_thread::sleep_for(1ms);
    WaveformCaptureOutcome outcome;
    outcome.report.cleanup_required = true;
    return outcome;
  });
  operations.collect_once();
  operations.start();
  const auto reply = operations.submit_operation(0, request(operations, "old-device"));
  until([&] { return executing.load(); }, "old device task did not start");
  fixture.replace_first_sound_endpoint();
  finish = true;
  check(terminal(operations, 0, reply.operation->id).report.cleanup_required,
        "old task lost cleanup evidence");
  check(!operations.observations().at(0).sound.cleanup_required, "replacement inherited old task cleanup flag");
}

void exceptions_and_stopping() {
  Fixture fixture;
  Collector throwing(fixture.config, [](auto, const auto &, const auto &, const auto &) -> WaveformCaptureOutcome {
    throw std::runtime_error("injected execution exception");
  });
  throwing.collect_once();
  throwing.start();
  const auto bad = throwing.submit_operation(0, request(throwing, "throws"));
  const auto failed = terminal(throwing, 0, bad.operation->id);
  check(failed.state == "failed" && failed.report.error && failed.report.error->code == "operation_failed",
        "execution exception escaped worker");
  check(throwing.observations().at(0).sound.cleanup_required, "execution exception did not require cleanup");

  std::atomic<int> calls{0};
  Collector stopping(fixture.config, [&](auto, const auto &,
                                          const std::atomic<bool> &stop_requested, const auto &) {
    ++calls;
    while (!stop_requested) std::this_thread::sleep_for(1ms);
    WaveformCaptureOutcome outcome;
    outcome.report.error = Error{"capture_stopped", "stopped after joining trigger"};
    return outcome;
  });
  stopping.collect_once();
  stopping.start();
  const auto active = stopping.submit_operation(0, request(stopping, "in-flight"));
  until([&] { return calls == 1; }, "stopping test did not enter executor");
  const auto waiting = stopping.submit_operation(0, request(stopping, "cancel-before-trigger"));
  stopping.stop();
  const auto stopped = stopping.operation(0, waiting.operation->id);
  check(stopped.operation && stopped.operation->state == "failed" &&
            stopped.operation->report.error->code == "service_stopping",
        "stop did not fail unexecuted waiting task");
  check(calls == 1, "stop executed waiting trigger");
  check(stopping.operation(0, active.operation->id).operation->state == "failed", "stop returned before active executor joined");
  check(stopping.submit_operation(0, request(stopping, "after-stop")).disposition == OperationDisposition::stopped, "stopped service accepted new work");
  check(stopping.submit_operation(0, request(stopping, "in-flight")).operation->id == active.operation->id,
        "terminal retry after stop lost task identity");
  stopping.stop();
}

void control_readback_survives_failure_and_retries_on_online_edge() {
  Fixture fixture;
  const std::string baudrate_key = "feature/sensor_baudrate";
  fixture.set_first_baudrate("128000");
  Collector collector(fixture.config);
  collector.collect_once();
  const auto initial = collector.observation(0).properties.at(baudrate_key);
  check(initial.text == "128000" && !initial.read_at.empty(), "initial control reading is missing");
  fixture.set_first_baudrate(std::nullopt);
  collector.collect_once();
  const auto failed = collector.observation(0);
  const auto &cached = failed.properties.at(baudrate_key);
  check(failed.control_attribute_error && failed.control_attribute_error->system_errno == ENOENT &&
        cached.text == initial.text && cached.read_at == initial.read_at && !cached.error,
        "whole control read failure erased the previous value or its timestamp");

  fixture.set_first_online(false);
  collector.start();
  until([&] {
    const auto current = collector.observation(0);
    return current.mapping && !current.online;
  }, "offline observation was not published");
  fixture.set_first_baudrate("256000");
  fixture.set_first_online(true);
  until([&] {
    const auto current = collector.observation(0);
    return current.online && !current.control_attribute_error && current.properties.at(baudrate_key).text == "256000";
  }, "online transition did not schedule an immediate control readback");

  Fixture initially_offline;
  initially_offline.set_first_online(false);
  initially_offline.set_first_baudrate("128000");
  Collector starting(initially_offline.config);
  starting.collect_once();
  const auto offline = starting.observation(0);
  check(offline.mapping && !offline.online && !offline.properties.count(baudrate_key) && !offline.control_attribute_error,
        "offline startup attempted live control readback");
}

void bounded_retention_preserves_first_request() {
  Fixture fixture;
  Collector operations(fixture.config, [](auto, const auto &task, const auto &, const auto &) { return success(task); });
  operations.collect_once();
  operations.start();
  std::string first_id; // 记录首次受理任务的 id，如 "sound-1a2b3c4d-1"；用于验证预算耗尽后重试仍能找回原任务。
  bool budget_reached = false;
  for (int index = 0; index < 1100; ++index) {
    const auto reply = operations.submit_operation(0, request(operations, "bounded-" + std::to_string(index)));
    if (reply.disposition == OperationDisposition::capacity_exhausted) { budget_reached = true; break; }
    check(reply.operation.has_value(), "retention request unexpectedly rejected");
    if (index == 0) first_id = reply.operation->id;
    check(terminal(operations, 0, reply.operation->id).state == "succeeded", "retention task failed");
  }
  check(budget_reached, "operation record budget not enforced");
  const auto original = operations.submit_operation(0, request(operations, "bounded-0"));
  check(original.operation && original.operation->id == first_id,
        "budget eviction allowed old trigger to be resubmitted");
}
} // namespace

int main() {
  try {
    request_boundaries();
    independent_serial_queues_and_idempotency();
    recovery_blocks_waiting_and_new_work();
    mixed_route_serialization_and_cleanup();
    replacement_during_cleanup();
    exceptions_and_stopping();
    control_readback_survives_failure_and_retries_on_online_edge();
    bounded_retention_preserves_first_request();
    std::cout << checks << " waveform operation checks passed (injected executor only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
