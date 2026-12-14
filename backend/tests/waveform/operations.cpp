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
      write(feature / "sensor_acquisition_mode", "off");
      write(feature / "sensor_alternating_feature_en", "1");
      write(feature / "sensor_alternating_raw_en", "0");
      write(feature / "sensor_alternating_sound_en", "0");
      write(feature / "sensor_poll_min_interval_ms", "500");
      write(feature / "sensor_poll_max_interval_ms", "2000");
      write(feature / "current_timestamp_clock", "realtime");
      write(raw / "current_timestamp_clock", "realtime");
      write(sound / "current_timestamp_clock", "realtime");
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

  fs::path first_feature() const { return root / "serial0-0/iio:device0"; }
  fs::path first_sound() const { return root / "serial0-0/iio:device1"; }
  fs::path first_raw() const { return root / "serial0-0/iio:device10"; }
  static void write_attr(const fs::path &path, const std::string &text) { write(path, text); }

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
          collector.observation(index).device_generation, id, {}};
}

// id 是队列传给执行器的任务 ID，如 "sound-1a2b3c4d-1"；本测试使用 "batch-" 前缀模拟成功批次。
WaveformCaptureOutcome success(const DeviceOperation &task) {
  const auto &id = task.id;
  auto batch = std::make_shared<WaveformBatch>();
  batch->id = "batch-" + id;
  batch->operation_id = id;
  batch->device_generation = task.request.expected_device_generation;
  batch->quality.source = 2;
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
  invalid = request(operations, "disabled");
  invalid.attribute_key = "feature/sensor_raw_capture";
  invalid.requested_value = "invalid";
  const auto disabled = operations.submit_operation(0, invalid);
  check(disabled.disposition == OperationDisposition::unsupported && disabled.error &&
        disabled.error->code == "raw_capture_disabled", "disabled route must take precedence over value validation");
  invalid.settings = {{"feature/sensor_acquisition_mode", "invalid"}};
  const auto config_disabled = operations.submit_operation(0, invalid);
  check(config_disabled.error && config_disabled.error->code == "configuration_disabled",
        "disabled configuration must take precedence over mixed arguments");
  invalid.settings = {{"feature/sensor_firmware_update", "1"}};
  const auto ota = operations.submit_operation(0, invalid);
  check(ota.error && ota.error->code == "firmware_update_disabled", "configuration masked OTA rejection");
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
  const auto repeated = operations.submit_operation(0, request(operations, "waiting"));
  check(repeated.disposition == OperationDisposition::accepted && repeated.operation &&
        repeated.operation->id == waiting.operation->id && repeated.operation->state == "queued",
        "retry must find the queued task even at capacity");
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

void reject_incomplete_results() {
  Fixture fixture;
  Collector operations(fixture.config, [](auto, const DeviceOperation &task, const auto &, const auto &) {
    WaveformCaptureOutcome result;
    if (task.request.client_request_id == "wrong-route")
      result.batch = std::make_shared<WaveformBatch>(); // 默认三轴负载，不能作为声音批次发布。
    return result;
  });
  operations.collect_once();
  operations.start();
  for (const auto *id : {"missing", "wrong-route"}) {
    const auto reply = operations.submit_operation(0, request(operations, id));
    check(reply.operation.has_value(), "invalid-result fixture rejected the request");
    const auto task = terminal(operations, 0, reply.operation->id);
    const auto sound = operations.observation(0).sound;
    check(task.state == "failed" && task.report.error && task.report.error->code == "incomplete_waveform_batch" &&
          !sound.batch && !sound.manual_batch && !sound.busy, "invalid waveform escaped into the snapshot");
  }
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
  std::string first_id;
  std::string window_start_id;
  std::string latest_id;
  // 连续执行超过 1024 项终态任务：按 FIFO 淘汰最早已结束记录，保持服务长期可受理且窗口内幂等可用。
  for (int index = 0; index < 1100; ++index) {
    const auto reply = operations.submit_operation(0, request(operations, "bounded-" + std::to_string(index)));
    check(reply.disposition == OperationDisposition::accepted && reply.operation.has_value(),
          "long-running service rejected new operation after 1024 completed tasks");
    if (index == 0) first_id = reply.operation->id;
    if (index == 100) window_start_id = reply.operation->id;
    if (index == 1099) latest_id = reply.operation->id;
    check(terminal(operations, 0, reply.operation->id).state == "succeeded", "retention task failed");
  }
  check(!operations.observation(0).sound.capture.unavailable,
        "device capability became unavailable after 1024 completed operations");
  check(operations.operation(0, first_id).disposition == OperationDisposition::not_found,
        "oldest completed operation was not evicted past 1024 retention window");
  const auto retained = operations.submit_operation(0, request(operations, "bounded-100"));
  check(retained.disposition == OperationDisposition::found &&
        retained.operation && retained.operation->id == window_start_id,
        "in-window request lost idempotency record");
  const auto recent = operations.submit_operation(0, request(operations, "bounded-1099"));
  check(recent.disposition == OperationDisposition::found &&
        recent.operation && recent.operation->id == latest_id,
        "latest request lost idempotency record");
  const auto reused = operations.submit_operation(0, request(operations, "bounded-0"));
  check(reused.disposition == OperationDisposition::accepted && reused.operation &&
        reused.operation->id != first_id && terminal(operations, 0, reused.operation->id).state == "succeeded",
        "request index retained an evicted task");
}

void multi_mode_stream_feature_and_configuration_operations() {
  Fixture fixture;
  fixture.config.enable_feature_capture = true;
  fixture.config.enable_raw_capture = true;
  fixture.config.enable_sound_capture = true;
  fixture.config.enable_configuration = true;
  fixture.set_first_baudrate("115200");

  std::atomic<unsigned> auto_raw_count{0}, auto_sound_count{0};
  std::atomic<bool> raw_stream_paused{false};
  std::atomic<bool> raw_stream_running{false};

  Collector::Executors executors;
  executors.waveform = [](auto, const DeviceOperation &task, const auto &, const auto &) {
    return success(task);
  };
  executors.feature = [&](std::size_t, const DeviceOperation &, const auto &, const auto &) {
    const auto f = fixture.first_feature();
    Fixture::write_attr(f / "in_temp_raw", "2850");
    Fixture::write_attr(f / "in_temp_scale", "10");
    Fixture::write_attr(f / "sensor_sample_age_ms", "0");
    Fixture::write_attr(f / "sensor_acquisition_status",
        "connection=ready route=none busy=0 manual_active=0 manual_pending=0 idle_reason=off "
        "requested_mode=off applied_mode=off config_version=1 applied_config_version=1 config_pending=0 feature_valid=1");
    FeatureCaptureOutcome outcome;
    outcome.report.route = DeviceRole::feature;
    outcome.report.kind = OperationKind::feature_capture;
    outcome.report.started_at = utc_now();
    AcquisitionState after_state;
    after_state.connection = "ready";
    after_state.route = "none";
    after_state.idle_reason = "off";
    after_state.requested_mode = "off";
    after_state.applied_mode = "off";
    after_state.config_version = 1;
    after_state.applied_config_version = 1;
    after_state.feature_valid = true;
    outcome.report.after_state = AcquisitionSnapshot{after_state, utc_now()};
    finish_operation(outcome.report);
    FeatureObservation feat;
    feat.report = outcome.report;
    feat.sample_age_ms = 0;
    feat.age_observed_at = std::chrono::steady_clock::now();
    feat.estimated_sample_at = utc_now();
    Measurement temp;
    temp.raw = 2850;
    temp.scale = 10.0;
    temp.offset = 0.0;
    temp.quantity = Quantity{28500.0, Unit::milli_celsius, 28.5, Unit::celsius};
    feat.measurements["temp"] = temp;
    outcome.feature = std::move(feat);
    return outcome;
  };
  executors.configuration = [&](std::size_t, const DeviceOperation &,
                                const std::map<std::string, std::string> &settings,
                                const auto &, const auto &) {
    if (settings.count("raw/current_timestamp_clock") && !raw_stream_running.load())
      raw_stream_paused = true;
    const auto f = fixture.first_feature();
    for (const auto &[key, value] : settings) {
      const auto slash = key.find('/');
      const auto role_str = key.substr(0, slash);
      const auto rel = key.substr(slash + 1);
      const auto base = role_str == "raw" ? fixture.first_raw() :
                        role_str == "sound" ? fixture.first_sound() : f;
      Fixture::write_attr(base / rel, value);
    }
    if (const auto it = settings.find("feature/sensor_acquisition_mode"); it != settings.end()) {
      const auto &m = it->second;
      const std::string route = m == "off" ? "none" : (m == "alternating" ? "raw" : m);
      const std::string idle = m == "off" ? "off" : "none";
      Fixture::write_attr(f / "sensor_acquisition_status",
          "connection=ready route=" + route + " busy=0 manual_active=0 manual_pending=0 idle_reason=" + idle +
          " requested_mode=" + m + " applied_mode=" + m +
          " config_version=2 applied_config_version=2 config_pending=0 feature_valid=1");
    }
    OperationReport report;
    report.route = DeviceRole::feature;
    report.kind = OperationKind::configuration;
    report.started_at = utc_now();
    finish_operation(report);
    return report;
  };
  executors.stream = [&](std::size_t, DeviceRole role, const std::string &rev, const std::string &gen,
                         const std::string &prefix, const std::atomic<bool> &stopping,
                         const std::function<bool()> &keep_running,
                         const std::function<void(std::shared_ptr<const WaveformBatch>)> &on_auto,
                         const std::function<void(bool, const std::optional<Error> &)> &on_state) {
    if (role == DeviceRole::raw) raw_stream_running = true;
    on_state(true, std::nullopt);
    std::uint64_t seq = 0;
    while (!stopping.load() && keep_running()) {
      auto batch = std::make_shared<WaveformBatch>();
      batch->id = prefix + "-" + std::to_string(++seq);
      batch->revision = rev;
      batch->device_generation = gen;
      batch->source_clock = "realtime";
      batch->completed_at = utc_now();
      batch->quality.id = seq;
      batch->quality.source = 1;
      if (role == DeviceRole::raw) {
        batch->samples.emplace<VibrationSamples>();
        ++auto_raw_count;
      } else {
        batch->samples.emplace<SoundSamples>();
        ++auto_sound_count;
      }
      on_auto(std::move(batch));
      std::this_thread::sleep_for(15ms);
    }
    if (role == DeviceRole::raw) raw_stream_running = false;
    on_state(false, std::nullopt);
    OperationReport report;
    report.route = role;
    report.kind = OperationKind::batch_capture;
    report.started_at = utc_now();
    finish_operation(report);
    return report;
  };

  Collector collector(fixture.config, std::move(executors));
  collector.collect_once();
  // off 模式下两台在线且 connection=ready 的设备均应视为服务就绪。
  check(collector.readiness().ready(), "idle off mode was treated as unhealthy");
  collector.start();

  // OTA 固件升级暂留白，必须返回 unsupported。
  OperationRequest ota{"feature/sensor_firmware_update", "1",
      collector.config().sensors[0].revision, collector.observation(0).device_generation, "ota-req", {}};
  check(collector.submit_operation(0, ota).disposition == OperationDisposition::unsupported,
        "OTA firmware update was not blocked at collector boundary");

  // 1. off 模式下手动单次特征采集并刷新缓存。
  OperationRequest feat_req{"feature/sensor_feature_capture", "1",
      collector.config().sensors[0].revision, collector.observation(0).device_generation, "manual-feat", {}};
  const auto feat_sub = collector.submit_operation(0, feat_req);
  check(feat_sub.operation && terminal(collector, 0, feat_sub.operation->id).state == "succeeded",
        "manual feature capture failed");
  check(collector.observation(0).has_ready_features(fixture.config.stale_after_ms),
        "manual feature capture did not publish fresh feature values");

  // 2. 组合配置切换至 alternating（raw + sound 双流），验证幂等、双流自动启动与自动批次发布。
  OperationRequest alt_req{"", "", collector.config().sensors[0].revision,
      collector.observation(0).device_generation, "cfg-alt",
      {{"feature/sensor_acquisition_mode", "alternating"},
       {"feature/sensor_alternating_feature_en", "0"},
       {"feature/sensor_alternating_raw_en", "1"},
       {"feature/sensor_alternating_sound_en", "1"},
       {"feature/sensor_raw_duration_ms", "1500"},
       {"feature/sensor_sound_duration_ms", "1200"}}};
  const auto alt_sub = collector.submit_operation(0, alt_req);
  check(alt_sub.operation && terminal(collector, 0, alt_sub.operation->id).state == "succeeded",
        "composite alternating configuration failed");
  const auto alt_dup = collector.submit_operation(0, alt_req);
  check(alt_dup.operation && alt_dup.operation->id == alt_sub.operation->id,
        "composite configuration idempotency lost");
  auto alt_conflict = alt_req;
  alt_conflict.settings["feature/sensor_raw_duration_ms"] = "2000";
  check(collector.submit_operation(0, alt_conflict).disposition == OperationDisposition::conflict,
        "changed composite settings with same request id was accepted");

  until([&] {
    const auto obs = collector.observation(0);
    return obs.raw.streaming && obs.sound.streaming &&
           obs.raw.batch && obs.raw.batch->source() == WaveformSource::automatic &&
           obs.sound.batch && obs.sound.batch->source() == WaveformSource::automatic;
  }, "automatic raw/sound streams did not publish batches in alternating mode");

  // 3. 自动收流期间执行手动单次声音与振动采集。
  check(!collector.observation(0).sound.capture.unavailable &&
        !collector.observation(0).raw.capture.unavailable,
        "owned automatic stream falsely blocked manual capture capability");
  const auto manual_sound = collector.submit_operation(0, request(collector, "manual-over-stream"));
  check(manual_sound.operation && terminal(collector, 0, manual_sound.operation->id).state == "succeeded",
        "manual sound capture failed while automatic stream was active");

  // 4. 自动收流期间修改 raw/current_timestamp_clock（自动暂停收流，写完后自动恢复）及串口波特率立即回读。
  OperationRequest clk_baud{"", "", collector.config().sensors[0].revision,
      collector.observation(0).device_generation, "cfg-clk-baud",
      {{"raw/current_timestamp_clock", "boottime"},
       {"feature/sensor_baudrate", "256000"}}};
  const auto cb_sub = collector.submit_operation(0, clk_baud);
  check(cb_sub.operation && terminal(collector, 0, cb_sub.operation->id).state == "succeeded",
        "clock + baudrate configuration failed");
  check(raw_stream_paused.load(), "active raw stream was not paused before changing timestamp clock");
  until([&] {
    const auto obs = collector.observation(0);
    return obs.raw.streaming && obs.properties.count("feature/sensor_baudrate") &&
           obs.properties.at("feature/sensor_baudrate").text == "256000";
  }, "raw stream did not resume or serial baudrate was not immediately refreshed");

  // 5. 切回 feature 模式后自动波形流干净退出。
  OperationRequest to_feat{"feature/sensor_acquisition_mode", "feature",
      collector.config().sensors[0].revision, collector.observation(0).device_generation, "cfg-feature", {}};
  const auto feat_mode = collector.submit_operation(0, to_feat);
  check(feat_mode.operation && terminal(collector, 0, feat_mode.operation->id).state == "succeeded",
        "switching back to feature mode failed");
  until([&] {
    const auto obs = collector.observation(0);
    return !obs.raw.streaming && !obs.sound.streaming;
  }, "waveform streams stayed active after leaving waveform mode");
}
} // namespace

int main() {
  try {
    request_boundaries();
    independent_serial_queues_and_idempotency();
    recovery_blocks_waiting_and_new_work();
    mixed_route_serialization_and_cleanup();
    replacement_during_cleanup();
    reject_incomplete_results();
    exceptions_and_stopping();
    control_readback_survives_failure_and_retries_on_online_edge();
    bounded_retention_preserves_first_request();
    multi_mode_stream_feature_and_configuration_operations();
    std::cout << checks << " waveform/feature/configuration operation checks passed (injected executor only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
