#pragma once

#include "common/time.hpp"
#include "domain/acquisition.hpp"
#include <exception>

namespace edgesense {

enum class OperationKind { observation, batch_capture };
enum class OperationPhase { preparing, reading, validating, cleaning_up, completed, failed };
inline const char *operation_phase_name(OperationPhase phase) {
  switch (phase) {
  case OperationPhase::preparing: return "preparing";
  case OperationPhase::reading: return "reading";
  case OperationPhase::validating: return "validating";
  case OperationPhase::cleaning_up: return "cleaning_up";
  case OperationPhase::completed: return "completed";
  case OperationPhase::failed: return "failed";
  }
  return "failed";
}

// 每个设备、每次操作独立持有；仅记录公共语义，不含声音包计数等业务字段。
struct OperationReport {
  DeviceRole route = DeviceRole::feature;
  OperationKind kind = OperationKind::observation;
  OperationPhase phase = OperationPhase::preparing;
  std::string started_at; // 操作开始执行的 UTC，例 "2026-11-16T03:20:10Z"；未执行/仍排队时可为空；由操作上下文生成。
  std::string finished_at; // 操作结束的 UTC，例 "2026-11-16T03:20:11Z"；尚未结束为空；由 finish_operation 生成。
  std::optional<AcquisitionSnapshot> before_state;
  std::optional<AcquisitionSnapshot> after_state;
  std::optional<Error> error;
  bool cleanup_required = false;
  std::vector<Error> cleanup_errors;
  bool succeeded() const { return phase == OperationPhase::completed && !error && !cleanup_required; }
};

inline void finish_operation(OperationReport &report) {
  if (report.cleanup_required && !report.error)
    report.error = Error{"cleanup_required", "设备资源清理未确认"};
  report.phase = report.error ? OperationPhase::failed : OperationPhase::completed;
  if (report.finished_at.empty()) report.finished_at = utc_now();
}

class OperationContext {
public:
  OperationContext(OperationReport &report, DeviceRole route, OperationKind kind) : report_(report) {
    report_ = {};
    report_.route = route;
    report_.kind = kind;
    report_.started_at = utc_now();
  }
  ~OperationContext() noexcept {
    try { finish_operation(report_); }
    catch (...) { report_.phase = OperationPhase::failed; }
  }
  OperationContext(const OperationContext &) = delete;
  OperationContext &operator=(const OperationContext &) = delete;
  void phase(OperationPhase phase) { report_.phase = phase; }
  void before(const AcquisitionSnapshot &state) { report_.before_state = state; }
  void after(const AcquisitionSnapshot &state) { report_.after_state = state; }
  void fail(Error error) { if (!report_.error) report_.error = std::move(error); }
  void cleanup_error(Error error) {
    report_.cleanup_required = true;
    report_.cleanup_errors.push_back(std::move(error));
  }
  void cleanup_exception(const char *message) noexcept {
    report_.cleanup_required = true;
    try { report_.cleanup_errors.push_back({"cleanup_failed", message}); } catch (...) {}
  }
private:
  OperationReport &report_;
};

// 所有早退发生在回调中；公共上下文完成后调用方再发布数据，避免返回值与析构顺序耦合。
template<typename Function>
void run_operation(OperationReport &report, DeviceRole route, OperationKind kind, Function &&function) {
  OperationContext context(report, route, kind);
  try { if (auto error = function(context)) context.fail(*error); }
  catch (const std::exception &error) { context.fail({"operation_failed", error.what()}); }
  catch (...) { context.fail({"operation_failed", "设备操作出现未知异常"}); }
}

} // namespace edgesense
