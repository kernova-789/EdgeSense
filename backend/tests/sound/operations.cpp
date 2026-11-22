#include "collector/sound_operations.hpp"

#include <atomic>
#include <chrono>
#include <future>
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

std::vector<SensorConfig> sensors() {
  return {{"one", "first", "RS485-1", "xyzs", "serial0-0"},
          {"two", "second", "RS485-2", "xyzs", "serial1-0"}};
}
// id 是测试客户端去重 ID，如 "before-start"；cfg-one/generation-one 为注入校验器使用的占位值，不是生产格式示例。
SoundOperationRequest request(const std::string &id) {
  return {"feature/sensor_sound_capture", "1", "cfg-one", "generation-one", id};
}
// id 是队列传给执行器的任务 ID，如 "sound-1a2b3c4d-1"；本测试使用 "batch-" 前缀模拟成功批次。
SoundCaptureOutcome success(const std::string &id) {
  auto batch = std::make_shared<SoundBatch>();
  batch->id = "batch-" + id;
  batch->operation_id = id;
  SoundCaptureOutcome outcome;
  outcome.batch = std::move(batch);
  return outcome;
}
// id 填 submit 返回的任务 ID，如 "sound-1a2b3c4d-1"；轮询该任务，不能填 request 的客户端 ID。
SoundOperation terminal(SoundOperations &operations, std::size_t index, const std::string &id) {
  SoundOperation result;
  until([&] {
    const auto reply = operations.get(index, id);
    if (!reply.operation) throw std::runtime_error("accepted operation disappeared");
    result = *reply.operation;
    return result.state == "succeeded" || result.state == "failed";
  }, "operation did not finish");
  return result;
}

void request_boundaries() {
  std::atomic<int> executed{0};
  SoundOperations operations(sensors(), [&](auto, const auto &, const auto &id, const auto &) {
    ++executed;
    return success(id);
  }, {});
  check(operations.submit(0, request("before-start")).disposition == OperationDisposition::stopped, "stopped queue accepted work");
  operations.start();
  auto invalid = request("invalid");
  invalid.attribute_key = "feature/../sensor_sound_capture";
  check(operations.submit(0, invalid).disposition == OperationDisposition::unsupported, "arbitrary path accepted");
  invalid = request("invalid"); invalid.requested_value = "0";
  check(operations.submit(0, invalid).disposition == OperationDisposition::unsupported, "invalid trigger value accepted");
  invalid = request("invalid"); invalid.expected_revision.clear();
  check(operations.submit(0, invalid).disposition == OperationDisposition::invalid_request, "missing revision accepted");
  invalid = request("invalid"); invalid.expected_device_generation.clear();
  check(operations.submit(0, invalid).disposition == OperationDisposition::invalid_request, "missing generation accepted");
  invalid = request("bad/request");
  check(operations.submit(0, invalid).disposition == OperationDisposition::invalid_request, "unsafe request id accepted");
  check(operations.submit(2, request("unknown")).disposition == OperationDisposition::not_found, "unknown sensor accepted");
  check(operations.get(0, "missing").disposition == OperationDisposition::not_found, "missing operation guessed");
  check(executed == 0, "rejected request reached executor");
}

void independent_serial_queues_and_idempotency() {
  std::atomic<int> entered[2]{{0}, {0}};
  std::atomic<int> generation{1};
  std::atomic<bool> release[2]{{false}, {false}};
  SoundOperations operations(sensors(), [&](std::size_t index, const auto &, const auto &id,
                                            const std::atomic<bool> &stopping) {
    ++entered[index];
    while (!release[index] && !stopping) std::this_thread::sleep_for(1ms);
    return success(id);
  }, [&](auto, const auto &submitted) -> std::optional<Error> {
    if (submitted.expected_device_generation != "generation-" + std::string(generation == 1 ? "one" : "two"))
      return Error{"device_changed", "device changed"};
    return std::nullopt;
  });
  operations.start();
  const auto first = operations.submit(0, request("once"));
  check(first.operation && first.disposition == OperationDisposition::accepted, "first request not accepted asynchronously");
  until([&] { return entered[0] == 1; }, "first device did not start");
  const auto duplicate = operations.submit(0, request("once"));
  check(duplicate.operation && duplicate.operation->id == first.operation->id,
        "retry created another task");
  auto conflict = request("once"); conflict.expected_revision = "cfg-other";
  const auto conflict_reply = operations.submit(0, conflict);
  check(conflict_reply.disposition == OperationDisposition::conflict && conflict_reply.error->code == "request_id_conflict",
        "same id with changed parameters not rejected");
  const auto waiting = operations.submit(0, request("waiting"));
  check(waiting.operation.has_value(), "one waiting task not accepted");
  check(operations.submit(0, request("overflow")).disposition == OperationDisposition::conflict, "unbounded pending queue");
  const auto other = operations.submit(1, request("once"));
  check(other.operation && other.operation->id != first.operation->id,
        "different sensors shared request id namespace");
  until([&] { return entered[1] == 1; }, "other device blocked behind first device");
  check(operations.get(1, first.operation->id).disposition == OperationDisposition::not_found, "cross-sensor operation leaked");
  check(operations.status(0).busy && operations.status(1).busy, "busy status lost active tasks");
  generation = 2; // 受理后重连，排队中的旧代次不能执行。
  release[0] = true; release[1] = true;
  check(terminal(operations, 0, first.operation->id).state == "succeeded", "first task failed");
  const auto stale = terminal(operations, 0, waiting.operation->id);
  check(stale.state == "failed" && stale.report.error && stale.report.error->code == "device_changed",
        "queued generation was not revalidated");
  check(terminal(operations, 1, other.operation->id).state == "succeeded", "independent task failed");
  check(entered[0] == 1 && entered[1] == 1, "invalid or duplicate task triggered executor");
  const auto after_reconnect = operations.submit(0, request("once"));
  check(after_reconnect.operation && after_reconnect.operation->id == first.operation->id && after_reconnect.disposition == OperationDisposition::found,
        "old request retry after reconnect did not return its terminal task");
  check(!operations.status(0).busy, "completed queue remained busy");
}

void recovery_blocks_waiting_and_new_work() {
  std::atomic<int> calls{0};
  std::atomic<bool> release{false};
  SoundOperations operations(sensors(), [&](auto, const auto &, const auto &,
                                            const std::atomic<bool> &stopping) {
    ++calls;
    while (!release && !stopping) std::this_thread::sleep_for(1ms);
    SoundCaptureOutcome outcome;
    outcome.report.error = Error{"cleanup_failed", "cleanup failed"};
    outcome.report.cleanup_required = true;
    return outcome;
  }, {});
  operations.start();
  const auto first = operations.submit(0, request("cleanup-fails"));
  until([&] { return calls == 1; }, "cleanup task did not start");
  const auto waiting = operations.submit(0, request("already-waiting"));
  check(waiting.operation.has_value(), "cleanup test waiting task rejected too early");
  release = true;
  check(terminal(operations, 0, first.operation->id).state == "failed", "cleanup failure reported success");
  const auto blocked = terminal(operations, 0, waiting.operation->id);
  check(blocked.state == "failed" && blocked.report.error && blocked.report.error->code == "cleanup_required",
        "queued task ran after unconfirmed cleanup");
  check(calls == 1, "cleanup-required queue invoked executor again");
  check(operations.status(0).cleanup_required, "cleanup-required state lost");
  const auto rejected = operations.submit(0, request("new-work"));
  check(rejected.disposition == OperationDisposition::conflict && rejected.error->code == "cleanup_required",
        "new work accepted before cleanup");
}

void replacement_during_cleanup() {
  std::atomic<bool> executing{false}, finish{false};
  SoundOperations operations(sensors(), [&](auto, const auto &, const auto &, const auto &stopping) {
    executing = true;
    while (!finish && !stopping) std::this_thread::sleep_for(1ms);
    SoundCaptureOutcome outcome;
    outcome.report.cleanup_required = true;
    return outcome;
  }, {});
  operations.start();
  const auto reply = operations.submit(0, request("old-device"));
  until([&] { return executing.load(); }, "old device task did not start");
  operations.on_device_identity_changed(0);
  finish = true;
  check(terminal(operations, 0, reply.operation->id).report.cleanup_required,
        "old task lost cleanup evidence");
  check(!operations.status(0).cleanup_required, "replacement inherited old task cleanup flag");
}

void exceptions_and_stopping() {
  SoundOperations throwing(sensors(), [](auto, const auto &, const auto &, const auto &) -> SoundCaptureOutcome {
    throw std::runtime_error("injected execution exception");
  }, {});
  throwing.start();
  const auto bad = throwing.submit(0, request("throws"));
  const auto failed = terminal(throwing, 0, bad.operation->id);
  check(failed.state == "failed" && failed.report.error && failed.report.error->code == "operation_failed",
        "execution exception escaped worker");
  check(throwing.status(0).cleanup_required, "execution exception did not require cleanup");

  std::atomic<int> calls{0};
  SoundOperations stopping(sensors(), [&](auto, const auto &, const auto &,
                                          const std::atomic<bool> &stop_requested) {
    ++calls;
    while (!stop_requested) std::this_thread::sleep_for(1ms);
    SoundCaptureOutcome outcome;
    outcome.report.error = Error{"capture_stopped", "stopped after joining trigger"};
    return outcome;
  }, {});
  stopping.start();
  const auto active = stopping.submit(0, request("in-flight"));
  until([&] { return calls == 1; }, "stopping test did not enter executor");
  const auto waiting = stopping.submit(0, request("cancel-before-trigger"));
  stopping.stop();
  const auto stopped = stopping.get(0, waiting.operation->id);
  check(stopped.operation && stopped.operation->state == "failed" &&
            stopped.operation->report.error->code == "service_stopping",
        "stop did not fail unexecuted waiting task");
  check(calls == 1, "stop executed waiting trigger");
  check(stopping.get(0, active.operation->id).operation->state == "failed", "stop returned before active executor joined");
  check(stopping.submit(0, request("after-stop")).disposition == OperationDisposition::stopped, "stopped service accepted new work");
  check(stopping.submit(0, request("in-flight")).operation->id == active.operation->id,
        "terminal retry after stop lost task identity");
  stopping.stop();
}

void bounded_retention_preserves_first_request() {
  SoundOperations operations(sensors(), [](auto, const auto &, const auto &id, const auto &) { return success(id); }, {});
  operations.start();
  std::string first_id; // 记录首次受理任务的 id，如 "sound-1a2b3c4d-1"；用于验证预算耗尽后重试仍能找回原任务。
  bool budget_reached = false;
  for (int index = 0; index < 1100; ++index) {
    const auto reply = operations.submit(0, request("bounded-" + std::to_string(index)));
    if (reply.disposition == OperationDisposition::capacity_exhausted) { budget_reached = true; break; }
    check(reply.operation.has_value(), "retention request unexpectedly rejected");
    if (index == 0) first_id = reply.operation->id;
    check(terminal(operations, 0, reply.operation->id).state == "succeeded", "retention task failed");
  }
  check(budget_reached, "operation record budget not enforced");
  const auto original = operations.submit(0, request("bounded-0"));
  check(original.operation && original.operation->id == first_id,
        "budget eviction allowed old trigger to be resubmitted");
}
} // namespace

int main() {
  try {
    request_boundaries();
    independent_serial_queues_and_idempotency();
    recovery_blocks_waiting_and_new_work();
    replacement_during_cleanup();
    exceptions_and_stopping();
    bounded_retention_preserves_first_request();
    std::cout << checks << " sound operation checks passed (injected executor only)\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
