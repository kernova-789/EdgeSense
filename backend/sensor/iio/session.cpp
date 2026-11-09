#include "sensor/iio/session.hpp"

namespace edgesense {

IioSession::IioSession(SysfsIo &attributes, IioStream &stream, DeviceAccess &access,
    const DeviceMapping &mapping, DeviceRole role, OperationContext &operation)
    : attributes_(attributes), stream_(stream), access_(access), mapping_(mapping),
      endpoint_(role_path(mapping, role)), operation_(operation) {}

IioSession::~IioSession() noexcept {
  operation_.phase(OperationPhase::cleaning_up);
  try { stop_buffer(); }
  catch (const std::exception &error) { operation_.cleanup_exception(error.what()); }
  catch (...) { operation_.cleanup_exception("IIO Buffer 清理出现未知异常"); }
  stream_.close_stream();
  if (ownership_attempted_) access_.release();
}

std::optional<Error> IioSession::acquire() {
  if (endpoint_.empty()) return Error{"device_missing", "IIO 端点缺失"};
  ownership_attempted_ = true;
  if (const auto error = access_.acquire(mapping_)) return error;
  const auto identity = access_.identity(mapping_);
  if (!identity) return identity.error;
  identity_ = *identity.data;
  const auto buffer = attributes_.read_text(endpoint_ / "buffer/enable");
  if (!buffer) return buffer.error;
  if (*buffer.data != "0") return Error{"external_buffer_active", "IIO Buffer 已有消费者"};
  return std::nullopt;
}

std::optional<Error> IioSession::verify_identity() {
  const auto current = access_.identity(mapping_);
  if (!current || *current.data != identity_)
    return Error{"device_changed", "IIO 会话的设备身份已变化"};
  return std::nullopt;
}

std::optional<Error> IioSession::open_stream() {
  if (const auto error = stream_.open_stream(endpoint_)) return error;
  return verify_identity();
}

std::optional<Error> IioSession::enable_buffer() {
  if (!buffer_owned_) return Error{"device_not_owned", "未取得 Buffer 配置所有权"};
  if (const auto error = verify_identity()) return error;
  if (const auto error = attributes_.write_text(endpoint_ / "buffer/enable", "1")) return error;
  const auto enabled = attributes_.read_text(endpoint_ / "buffer/enable");
  if (!enabled) return enabled.error;
  if (*enabled.data != "1") return Error{"configuration_unconfirmed", "IIO Buffer 未确认启用"};
  return std::nullopt;
}

void IioSession::stop_buffer() {
  if (!buffer_owned_) return;
  if (const auto error = verify_identity()) { operation_.cleanup_error(*error); return; }
  if (const auto error = attributes_.write_text(endpoint_ / "buffer/enable", "0")) {
    operation_.cleanup_error(*error);
    return;
  }
  const auto disabled = attributes_.read_text(endpoint_ / "buffer/enable");
  if (!disabled) operation_.cleanup_error(*disabled.error);
  else if (*disabled.data != "0") operation_.cleanup_error({"cleanup_unconfirmed", "IIO Buffer 未确认关闭"});
}

} // namespace edgesense
