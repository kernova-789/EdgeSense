#include "sensor/acquisition_state.hpp"

#include <charconv>
#include <set>
#include <sstream>

namespace edgesense {

Result<AcquisitionState> parse_acquisition_state(const std::string &text) {
  const auto invalid = []() -> Result<AcquisitionState> {
    return {std::nullopt, Error{"invalid_acquisition_status", "调度状态字段缺失、重复或无效"}};
  };
  std::map<std::string, std::string> fields;
  std::istringstream tokens(text);
  std::string token;
  while (tokens >> token) {
    const auto separator = token.find('=');
    if (separator == std::string::npos || separator == 0 || separator + 1 == token.size() ||
        !fields.emplace(token.substr(0, separator), token.substr(separator + 1)).second)
      return invalid();
  }
  for (const auto *name : {"connection", "route", "busy", "manual_active", "manual_pending",
      "idle_reason", "requested_mode", "applied_mode", "config_version",
      "applied_config_version", "config_pending"})
    if (!fields.count(name)) return invalid();
  for (const auto *name : {"busy", "manual_active", "manual_pending", "config_pending"})
    if (fields.at(name) != "0" && fields.at(name) != "1") return invalid();
  const std::set<std::string> connections{"startup", "matching", "switching", "configuring",
      "verifying", "ready", "backoff", "stopped"};
  const std::set<std::string> routes{"none", "feature", "raw", "sound"};
  const std::set<std::string> modes{"feature", "raw", "sound", "alternating"};
  if (!connections.count(fields.at("connection")) || !routes.count(fields.at("route")) ||
      !modes.count(fields.at("requested_mode")) ||
      (fields.at("applied_mode") != "none" && !modes.count(fields.at("applied_mode"))))
    return invalid();
  AcquisitionState state;
  state.connection = fields.at("connection");
  state.requested_mode = fields.at("requested_mode");
  state.applied_mode = fields.at("applied_mode");
  const auto number = [&](const char *key, std::uint64_t &value) {
    const auto &input = fields.at(key);
    const auto parsed = std::from_chars(input.data(), input.data() + input.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == input.data() + input.size();
  };
  if (!number("config_version", state.config_version) ||
      !number("applied_config_version", state.applied_config_version)) return invalid();
  state.config_pending = fields.at("config_pending") == "1";
  if (state.config_pending != (state.config_version != state.applied_config_version) ||
      (state.applied_mode == "none") != (state.applied_config_version == 0) ||
      (!state.config_pending && state.requested_mode != state.applied_mode)) return invalid();
  return {state, std::nullopt};
}

std::optional<Error> manual_sound_schedule_error(const AcquisitionState &state,
    const std::optional<std::string> &alternating_sound_enabled) {
  if (state.requested_mode == "sound" || state.applied_mode == "sound")
    return Error{"automatic_sound_active", "自动声音模式与单批手动任务共享数据流，请先由设备配置方停用自动声音"};
  if (state.requested_mode == "alternating" || state.applied_mode == "alternating") {
    // Pending 时无法从新开关推断旧配置是否仍包含自动声音。
    if (state.config_pending)
      return Error{"driver_configuration_pending", "交替路线配置尚未生效，暂不能确认声音流归属"};
    if (!alternating_sound_enabled ||
        (*alternating_sound_enabled != "0" && *alternating_sound_enabled != "1"))
      return Error{"invalid_acquisition_status", "无法确认交替模式的声音路线开关"};
    if (*alternating_sound_enabled == "1")
      return Error{"automatic_sound_active", "交替模式已启用自动声音路线，请先由设备配置方停用自动声音"};
  }
  if (state.connection != "ready" || state.applied_mode == "none")
    return Error{"device_not_ready", "驱动尚未完成连接和配置"};
  // 不检查 raw busy/manual_active：批次间插入由驱动工作线程负责。
  return std::nullopt;
}

std::optional<Error> sound_capture_precondition(const Observation &observation) {
  if (!observation.online) return Error{"offline", "设备尚未上线"};
  if (!observation.sound_status) return Error{"invalid_sound_status", "尚无有效声音状态读回"};
  if (observation.sound_status->active) return Error{"device_busy", "驱动正在执行声音采集"};
  const auto text = [&](const char *key) -> std::optional<std::string> {
    const auto attribute = observation.attributes.find(key);
    if (attribute == observation.attributes.end() || attribute->second.error) return std::nullopt;
    return attribute->second.text;
  };
  const auto buffer = text("sound/buffer/enable");
  if (!buffer) return Error{"buffer_state_unknown", "无法确认声音 buffer 状态"};
  if (*buffer != "0") return Error{"external_buffer_active", "声音 buffer 已被其他消费者启用"};
  const auto status = observation.attributes.find("feature/sensor_acquisition_status");
  if (status == observation.attributes.end() || !status->second.text ||
      (status->second.error && status->second.error->code != "invalid_acquisition_status"))
    return Error{"acquisition_status_unavailable", "未取得新版驱动调度状态，未开放声音触发"};
  if (status->second.error) return status->second.error;
  const auto parsed = parse_acquisition_state(*status->second.text);
  if (!parsed) return parsed.error;
  return manual_sound_schedule_error(*parsed.data, text("feature/sensor_alternating_sound_en"));
}

} // namespace edgesense
