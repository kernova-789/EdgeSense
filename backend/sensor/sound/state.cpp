#include "sensor/sound/state.hpp"
#include "sensor/iio/text.hpp"
#include <limits>
#include <sstream>
namespace edgesense {
namespace {
Result<SoundStatus> invalid_sound_status() {
  return failure<SoundStatus>("invalid_sound_status", "声音状态字段缺失、重复或数值无效");
}
}
// 解析键值对，要求八个状态字段完整、唯一且范围正确。
// status_text 是完整驱动状态，如 "active=0 packets=64 sequence_gaps=0 crc_errors=0 ignored_bytes=0 buffer_drops=0 captures=7 error=0"。
Result<SoundStatus> parse_sound_status(const std::string &status_text) {
  std::istringstream tokens(status_text);
  std::map<std::string, std::int64_t> fields; // 状态字段名 → 已解析整数，如 {"packets", 64}、{"error", -5}；键不带 "sound/" 前缀。
  std::string token; // 逐项读取的 key=value，如 "packets=64"；不是整个状态行。
  while (tokens >> token) {
    const auto separator = token.find('=');
    if (separator == std::string::npos || separator == 0 || separator + 1 == token.size())
      return invalid_sound_status();
    const auto parsed = parse_integer(token.substr(separator + 1));
    if (!parsed || !fields.emplace(token.substr(0, separator), *parsed.data).second)
      return invalid_sound_status();
  }
  for (const auto *name : {"active", "packets", "sequence_gaps", "crc_errors", "ignored_bytes",
                           "buffer_drops", "captures", "error"})
    if (!fields.count(name)) return invalid_sound_status();
  if (fields.at("active") < 0 || fields.at("active") > 1 || fields.at("error") > 0 ||
      fields.at("error") < std::numeric_limits<std::int32_t>::min()) return invalid_sound_status();
  for (const auto *name : {"packets", "sequence_gaps", "crc_errors", "ignored_bytes",
                           "buffer_drops", "captures"})
    if (fields.at(name) < 0 ||
        static_cast<std::uint64_t>(fields.at(name)) > std::numeric_limits<std::uint32_t>::max())
      return invalid_sound_status();
  SoundStatus status;
  status.active = fields.at("active") == 1;
  status.packets = static_cast<std::uint32_t>(fields.at("packets"));
  status.sequence_gaps = static_cast<std::uint32_t>(fields.at("sequence_gaps"));
  status.crc_errors = static_cast<std::uint32_t>(fields.at("crc_errors"));
  status.ignored_bytes = static_cast<std::uint32_t>(fields.at("ignored_bytes"));
  status.buffer_drops = static_cast<std::uint32_t>(fields.at("buffer_drops"));
  status.captures = static_cast<std::uint32_t>(fields.at("captures"));
  status.error = static_cast<std::int32_t>(fields.at("error"));
  return {status, std::nullopt};
}

// alternating_sound_enabled 仅为实际开关读回 "0"/"1"，nullopt 表示未确认；不能以 "false" 或空串替代 "0"。
std::optional<Error> manual_sound_schedule_error(const AcquisitionState &state,
    const std::optional<std::string> &alternating_sound_enabled) {
  if (state.requested_mode == "sound" || state.applied_mode == "sound")
    return Error{"automatic_sound_active", "自动声音模式与单批手动任务共享数据流，请先由设备配置方停用自动声音"};
  if (state.requested_mode == "alternating" || state.applied_mode == "alternating") {
    // Pending 时无法从新开关推断旧配置是否仍包含自动声音。
    if (state.config_pending())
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


SoundObservation observe_sound(AttributeReader &reader) {
  SoundObservation result;
  result.supported = reader.supports("sound", "sound_capture_status");
  if (!result.supported) return result;
  const auto text = reader.read("sound", "sound_capture_status");
  if (!text) return result;
  const auto status = parse_sound_status(*text.data);
  if (status) result.status = *status.data;
  else reader.record_validation_error("sound/sound_capture_status", *status.error);
  return result;
}

std::optional<Error> sound_capture_precondition(bool online, const SoundObservation &sound,
    const AttributeObservations &properties, const std::optional<AcquisitionSnapshot> &acquisition) {
  if (!online) return Error{"offline", "设备尚未上线"};
  if (!sound.status) return Error{"invalid_sound_status", "尚无有效声音状态读回"};
  if (sound.status->active) return Error{"device_busy", "驱动正在执行声音采集"};
  // key 例 "sound/buffer/enable"；返回该节点文本如 "0"，缺失或有错误为 nullopt，不编造默认值。
  const auto text = [&](const char *key) -> std::optional<std::string> {
    const auto value = properties.find(key);
    if (value == properties.end() || value->second.error) return std::nullopt;
    return value->second.text;
  };
  const auto buffer = text("sound/buffer/enable");
  if (!buffer) return Error{"buffer_state_unknown", "无法确认声音 Buffer 状态"};
  if (*buffer != "0") return Error{"external_buffer_active", "声音 Buffer 已有消费者"};
  if (!acquisition) {
    const auto status = properties.find("feature/sensor_acquisition_status");
    if (status != properties.end() && status->second.error &&
        status->second.error->code == "invalid_acquisition_status") return status->second.error;
    return Error{"acquisition_status_unavailable", "驱动调度状态不可用"};
  }
  return manual_sound_schedule_error(acquisition->state, text("feature/sensor_alternating_sound_en"));
}
} // namespace edgesense
