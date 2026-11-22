#include "common/time.hpp"
#include "sensor/iio/acquisition_state.hpp"

#include <charconv>
#include <set>
#include <sstream>

namespace edgesense {

// text 来自 sensor_acquisition_status；完整示例见同名头文件，内容由空格分隔的键值对组成，如 "connection=ready ..."。
Result<AcquisitionState> parse_acquisition_state(const std::string &text) {
  const auto invalid_status = []() -> Result<AcquisitionState> {
    return {std::nullopt, Error{"invalid_acquisition_status", "调度状态字段缺失、重复或无效"}};
  };
  std::map<std::string, std::string> fields; // 字段名 → 原始值，例 {"connection", "ready"}、{"config_version", "8"}；后续校验枚举和整数。
  std::istringstream tokens(text);
  std::string token; // 逐个读到的 key=value，例 "connection=ready"；不包含键值对之间的空格。
  while (tokens >> token) {
    const auto separator = token.find('=');
    if (separator == std::string::npos || separator == 0 || separator + 1 == token.size() ||
        !fields.emplace(token.substr(0, separator), token.substr(separator + 1)).second)
      return invalid_status();
  }
  for (const auto *name : {"connection", "route", "busy", "manual_active", "manual_pending",
      "idle_reason", "requested_mode", "applied_mode", "config_version",
      "applied_config_version", "config_pending"})
    if (!fields.count(name)) return invalid_status();
  for (const auto *name : {"busy", "manual_active", "manual_pending", "config_pending"})
    if (fields.at(name) != "0" && fields.at(name) != "1") return invalid_status();
  // 连接阶段白名单，例如 "ready"；与驱动 connection 输出对应，不包含属性名或完整 key=value。
  static const std::set<std::string> connections{"startup", "matching", "switching", "configuring",
      "verifying", "ready", "backoff", "stopped"};
  // 实际路线白名单，例如 "none" 或 "sound"；不把 "alternating" 当作实际路线。
  static const std::set<std::string> routes{"none", "feature", "raw", "sound"};
  // 请求/生效模式白名单，例如 "alternating"；applied_mode 的启动值 "none" 在下方单独允许。
  static const std::set<std::string> modes{"feature", "raw", "sound", "alternating"};
  if (!connections.count(fields.at("connection")) || !routes.count(fields.at("route")) ||
      !modes.count(fields.at("requested_mode")) ||
      (fields.at("applied_mode") != "none" && !modes.count(fields.at("applied_mode"))))
    return invalid_status();
  AcquisitionState state;
  state.connection = fields.at("connection");
  state.route = fields.at("route");
  state.busy = fields.at("busy") == "1";
  state.manual_active = fields.at("manual_active") == "1";
  state.manual_pending = fields.at("manual_pending") == "1";
  state.idle_reason = fields.at("idle_reason");
  state.requested_mode = fields.at("requested_mode");
  state.applied_mode = fields.at("applied_mode");
  const auto parse_version = [&](const char *key, std::uint64_t &value) {
    const auto &input = fields.at(key);
    const auto parsed = std::from_chars(input.data(), input.data() + input.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == input.data() + input.size();
  };
  if (!parse_version("config_version", state.config_version) ||
      !parse_version("applied_config_version", state.applied_config_version)) return invalid_status();
  if ((fields.at("config_pending") == "1") != state.config_pending() ||
      (state.applied_mode == "none") != (state.applied_config_version == 0) ||
      (!state.config_pending() && state.requested_mode != state.applied_mode)) return invalid_status();
  return {state, std::nullopt};
}

Result<AcquisitionSnapshot> read_acquisition_snapshot(AttributeReader &reader) {
  if (const auto identity = reader.verified_device_identity(); !identity) return failure<AcquisitionSnapshot>(*identity.error);
  const auto text = reader.read("feature", "sensor_acquisition_status", true);
  if (!text) return failure<AcquisitionSnapshot>(*text.error);
  const auto state = parse_acquisition_state(*text.data);
  if (!state) {
    reader.record_validation_error("feature/sensor_acquisition_status", *state.error);
    return failure<AcquisitionSnapshot>(*state.error);
  }
  if (const auto identity = reader.verified_device_identity(); !identity) return failure<AcquisitionSnapshot>(*identity.error);
  return {AcquisitionSnapshot{*state.data,
      reader.observations().at("feature/sensor_acquisition_status").read_at}, std::nullopt};
}

Result<AcquisitionSnapshot> read_acquisition_snapshot(SysfsIo &io, const DeviceMapping &mapping) {
  const auto text = io.read_text(mapping.feature_path / "sensor_acquisition_status");
  if (!text) return failure<AcquisitionSnapshot>({"acquisition_status_unavailable", "无法读取驱动调度状态",
      text.error ? text.error->system_errno : 0});
  const auto state = parse_acquisition_state(*text.data);
  if (!state) return failure<AcquisitionSnapshot>(*state.error);
  return {AcquisitionSnapshot{*state.data, utc_now()}, std::nullopt};
}

} // namespace edgesense
