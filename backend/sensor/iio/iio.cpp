#include "sensor/iio/iio.hpp"

#include <charconv>
#include <set>
#include <sstream>

namespace edgesense {

// 本轮绑定静态规范和动态记录，设备变化时失效旧缓存。
// revision 复制配置修订，例如 "cfg-9ab7d2"，不填固件版本；规范和映射由外部提供稳定生命周期。
AttributeReader::AttributeReader(const DeviceMapping &mapping, const std::string &revision,
                                 const AttributeProfile &profile, AttributeObservations &observations, AttributeCache *cache,
                                 IioSysfs &sysfs)
    : sysfs_(sysfs), mapping_(mapping), initial_identity_(sysfs_.sysfs_identity(mapping)),
      observations_(observations), attribute_cache_(cache ? cache : &fallback_cache_),
      profile_(profile) {
  if (!initial_identity_ || attribute_cache_->device_identity_ != *initial_identity_.data ||
      attribute_cache_->config_revision_ != revision) {
    attribute_cache_->device_identity_ = initial_identity_.data.value_or("");
    attribute_cache_->config_revision_ = revision;
    attribute_cache_->clear_values();
  }
}

Result<std::string> AttributeReader::verified_device_identity() const {
  if (!initial_identity_) return initial_identity_;
  auto current_identity = sysfs_.sysfs_identity(mapping_);
  if (!current_identity) return current_identity;
  if (current_identity.data != initial_identity_.data)
    return failure<std::string>("device_changed", "读取属性期间设备目录身份发生变化");
  return current_identity;
}

// 检查白名单、单轮去重和跨轮刷新策略，再记录文本及支持状态。
// device_role 例 "sound"，attribute_path 例 "buffer/enable"；合成键为 "sound/buffer/enable"；成功文本例 "0"。
Result<std::string> AttributeReader::read(DeviceRole role,
                                         const std::string &attribute_path, bool fresh) {
  const auto key = attribute_key(role, attribute_path);
  const auto selected = profile_.find(key);
  if (selected == profile_.end())
    return {std::nullopt, Error{"unsupported_attribute", "当前型号未声明此属性"}};
  const auto &spec = selected->second;
  if (spec.access == AttributeAccess::write_only || spec.read_policy == AttributeReadPolicy::never)
    return {std::nullopt, Error{"write_only_attribute", "只写命令不作为属性值读取"}};
  if (role_path(mapping_, role).empty())
    return {std::nullopt, Error{"device_missing", "未发现属性所属的 IIO 设备"}};

  // 一轮内的同一属性只读取一次，包括后面的通道解析再次请求它时。
  const auto previous = observations_.find(key);
  if (!fresh && previous != observations_.end() && !previous->second.read_at.empty())
    return {previous->second.text, previous->second.error};

  Attribute attribute;
  const auto cached = attribute_cache_->entries_.find(key);
  const bool cache_valid = !fresh && spec.read_policy == AttributeReadPolicy::session &&
      cached != attribute_cache_->entries_.end();
  if (cache_valid) attribute = cached->second;
  else {
    auto result = sysfs_.read_text(role_path(mapping_, role) / attribute_path);
    attribute = {std::move(result.data), utc_now(), std::move(result.error), std::nullopt};
    if (attribute.text) attribute.present = true;
    else if (attribute.error && attribute.error->system_errno == ENOENT) attribute.present = false;
    // 失败不长期缓存，缺失属性恢复后下一轮即可重新确认。
    if (spec.read_policy == AttributeReadPolicy::session) {
      if (attribute.text && !attribute.error) attribute_cache_->entries_.insert_or_assign(key, attribute);
      else attribute_cache_->entries_.erase(key);
    }
  }
  observations_.insert_or_assign(key, attribute);
  return {attribute.text, attribute.error};
}

// 只检查只写入口是否存在，绝不 open/read 命令文件。
void AttributeReader::probe_command(const AttributeSpec &spec) {
  const auto key = attribute_key(spec.device_role, spec.attribute_path);
  auto &attribute = observations_[key];
  const auto probe = sysfs_.probe(role_path(mapping_, spec.device_role) / spec.attribute_path);
  attribute.present = probe.data;
  if (!probe) attribute.error = probe.error;
  else if (!*probe.data) attribute.error = Error::from_errno("探测 " + key, ENOENT);
}

// 按型号清单补齐本轮观察，缺少整个角色时不生成伪读回。
bool AttributeReader::read_remaining(AttributeScope scope,
                                     const std::function<bool()> &should_abort) {
  for (const auto &entry : profile_) {
    const auto &spec = entry.second;
    const bool uses_serial = spec.read_policy == AttributeReadPolicy::slow;
    if ((scope == AttributeScope::telemetry && uses_serial) ||
        (scope == AttributeScope::control && !uses_serial)) continue;
    if (should_abort && should_abort()) return false;
    if (role_path(mapping_, spec.device_role).empty()) {
      auto &attribute = observations_[entry.first];
      attribute.present = false;
      attribute.error = Error{"device_missing", "未发现属性所属的 IIO 设备"};
      continue;
    }
    if (spec.access == AttributeAccess::write_only || spec.read_policy == AttributeReadPolicy::never)
      probe_command(spec); // 只检查入口是否存在，不 open/read 命令文件。
    else read(spec.device_role, spec.attribute_path);
  }
  return true;
}

// 保留原属性文本，同时附上解析失败原因。
// key 例 "sound/sound_capture_status"；只给已记录属性附加错误，原文和读取时间仍保留。
void AttributeReader::record_validation_error(const std::string &key, const Error &error) {
  observations_.at(key).error = error;
}

std::optional<std::map<std::string, std::string>> parse_status_fields(const std::string &text) {
  std::map<std::string, std::string> fields;
  std::istringstream input(text);
  for (std::string token; input >> token;) {
    const auto separator = token.find('=');
    if (separator == std::string::npos || separator == 0 || separator + 1 == token.size() ||
        !fields.emplace(token.substr(0, separator), token.substr(separator + 1)).second)
      return std::nullopt;
  }
  return fields;
}

// text 来自 sensor_acquisition_status；完整示例见同名头文件，内容由空格分隔的键值对组成，如 "connection=ready ..."。
Result<AcquisitionState> parse_acquisition_state(const std::string &text) {
  const auto invalid_status = []() -> Result<AcquisitionState> {
    return {std::nullopt, Error{"invalid_acquisition_status", "调度状态字段缺失、重复或无效"}};
  };
  const auto parsed_fields = parse_status_fields(text);
  if (!parsed_fields) return invalid_status();
  const auto &fields = *parsed_fields;
  for (const auto *name : {"connection", "route", "busy", "manual_active", "manual_pending",
      "idle_reason", "requested_mode", "applied_mode", "config_version",
      "applied_config_version", "config_pending", "feature_valid"})
    if (!fields.count(name)) return invalid_status();
  for (const auto *name : {"busy", "manual_active", "manual_pending", "config_pending", "feature_valid"})
    if (fields.at(name) != "0" && fields.at(name) != "1") return invalid_status();
  // 连接阶段白名单，例如 "ready"；与驱动 connection 输出对应，不包含属性名或完整 key=value。
  static const std::set<std::string> connections{"startup", "matching", "switching", "configuring",
      "verifying", "ready", "backoff", "stopped"};
  // 实际路线白名单，例如 "none" 或 "sound"；不把 "alternating" 当作实际路线。
  static const std::set<std::string> routes{"none", "feature", "raw", "sound"};
  // 请求/生效模式白名单，例如 "alternating"；applied_mode 的启动值 "none" 在下方单独允许。
  static const std::set<std::string> modes{"feature", "raw", "sound", "alternating", "off"};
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
  state.feature_valid = fields.at("feature_valid") == "1";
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

Result<AcquisitionSnapshot> decode_acquisition_snapshot(const Result<std::string> &text) {
  if (!text) return failure<AcquisitionSnapshot>(*text.error);
  auto state = parse_acquisition_state(*text.data);
  if (!state) return failure<AcquisitionSnapshot>(*state.error);
  return {AcquisitionSnapshot{std::move(*state.data), utc_now()}, std::nullopt};
}

Result<AcquisitionSnapshot> AttributeReader::acquisition_snapshot() {
  if (const auto identity = verified_device_identity(); !identity)
    return failure<AcquisitionSnapshot>(*identity.error);
  auto snapshot = decode_acquisition_snapshot(read(DeviceRole::feature, "sensor_acquisition_status", true));
  const auto key = attribute_key(DeviceRole::feature, "sensor_acquisition_status");
  if (!snapshot && snapshot.error->code == "invalid_acquisition_status")
    record_validation_error(key, *snapshot.error);
  if (!snapshot) return snapshot;
  if (const auto identity = verified_device_identity(); !identity)
    return failure<AcquisitionSnapshot>(*identity.error);
  snapshot.data->observed_at = observations_.at(key).read_at;
  return snapshot;
}


} // namespace edgesense
