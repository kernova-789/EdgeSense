#include "sensor/attribute_reader.hpp"

#include "sensor/sensor.hpp"
#include <cerrno>
#include <limits>
#include <sstream>
#include <sys/stat.h>

namespace edgesense {
namespace {
constexpr auto slow_read_interval = std::chrono::seconds{30};

// 路径、型号、修订和目录 inode 共同决定缓存是否仍属于当前设备。
std::string mapping_identity(const DeviceMapping &mapping, const std::string &revision) {
  std::ostringstream identity;
  identity << mapping.parent << '\n' << mapping.model << '\n' << revision;
  for (const auto *path : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path}) {
    identity << '\n' << path->string();
    struct stat directory_status{};
    if (!path->empty() && ::stat(path->c_str(), &directory_status) == 0)
      identity << ':' << directory_status.st_dev << ':' << directory_status.st_ino;
    else identity << ":missing";
  }
  return identity.str();
}

// 统一构造声音状态格式或范围校验错误。
Result<SoundStatus> invalid_sound_status() {
  return {std::nullopt, Error{"invalid_sound_status", "声音状态字段缺失、重复或数值无效"}};
}
} // namespace

// 本轮绑定设备与输出观察，必要时失效旧缓存并建立属性支持表。
AttributeReader::AttributeReader(const DeviceMapping &mapping, const std::string &revision,
                                 Observation &observation, AttributeCache *cache,
                                 std::chrono::steady_clock::time_point cache_now)
    : mapping_(mapping), observation_(observation), attribute_cache_(cache ? cache : &fallback_cache_),
      cache_reference_time_(cache_now) {
  const auto identity = mapping_identity(mapping, revision);
  if (attribute_cache_->device_fingerprint != identity) {
    attribute_cache_->device_fingerprint = identity;
    attribute_cache_->entries.clear();
  }
  for (const auto &spec : attributes_for_model(mapping.model))
    attribute_specs_by_key_.emplace(spec.device_role + "/" + spec.attribute_path, &spec);
  for (const auto &spec : all_attribute_specs()) {
    const auto key = spec.device_role + "/" + spec.attribute_path;
    const auto selected = attribute_specs_by_key_.find(key);
    const auto &description = selected != attribute_specs_by_key_.end() ? *selected->second : spec;
    AttributeCapability capability;
    capability.supported = selected != attribute_specs_by_key_.end();
    capability.access = attribute_access_name(description.access);
    capability.read_policy = attribute_read_policy_name(description.read_policy);
    capability.required = description.required;
    if (!capability.supported) capability.reason = "model_not_supported";
    else if (role_path(spec.device_role).empty()) {
      capability.present = false;
      capability.reason = "device_missing";
    }
    observation_.attribute_capabilities.emplace(key, std::move(capability));
  }
}

// 将 feature/raw/sound 角色映射到实际发现的目录。
const std::filesystem::path &AttributeReader::role_path(const std::string &device_role) const {
  if (device_role == "feature") return mapping_.feature_path;
  if (device_role == "raw") return mapping_.raw_path;
  if (device_role == "sound") return mapping_.sound_path;
  static const std::filesystem::path empty_path;
  return empty_path;
}

// 检查白名单、单轮去重和跨轮刷新策略，再记录文本及支持状态。
Result<std::string> AttributeReader::read(const std::string &device_role,
                                         const std::string &attribute_path) {
  const auto key = device_role + "/" + attribute_path;
  const auto selected = attribute_specs_by_key_.find(key);
  if (selected == attribute_specs_by_key_.end())
    return {std::nullopt, Error{"unsupported_attribute", "当前型号未声明此属性"}};
  const auto &spec = *selected->second;
  if (spec.access == AttributeAccess::write_only || spec.read_policy == AttributeReadPolicy::never)
    return {std::nullopt, Error{"write_only_attribute", "只写命令不作为属性值读取"}};
  if (role_path(device_role).empty())
    return {std::nullopt, Error{"device_missing", "未发现属性所属的 IIO 设备"}};

  // 一轮内的同一属性只读取一次，包括后面的通道解析再次请求它时。
  const auto previous = observation_.attributes.find(key);
  if (previous != observation_.attributes.end())
    return {previous->second.text, previous->second.error};

  Attribute attribute;
  const auto cached = attribute_cache_->entries.find(key);
  const bool cache_valid = cached != attribute_cache_->entries.end() && cached->second.attribute.text &&
      !cached->second.attribute.error && cache_reference_time_ >= cached->second.cache_updated_at &&
      (spec.read_policy == AttributeReadPolicy::session ||
       (spec.read_policy == AttributeReadPolicy::slow &&
        cache_reference_time_ - cached->second.cache_updated_at < slow_read_interval));
  if (cache_valid) attribute = cached->second.attribute;
  else {
    auto result = read_attribute(role_path(device_role) / attribute_path);
    attribute = {std::move(result.data), utc_now(), std::move(result.error)};
    // 失败不长期缓存，缺失属性恢复后下一轮即可重新确认。
    if (spec.read_policy != AttributeReadPolicy::periodic)
      attribute_cache_->entries[key] = {attribute, cache_reference_time_};
  }
  auto &capability = observation_.attribute_capabilities.at(key);
  if (attribute.text) capability.present = true;
  else if (attribute.error && attribute.error->system_errno == ENOENT) capability.present = false;
  capability.reason = attribute.error ? attribute.error->code : "";
  observation_.attributes.emplace(key, attribute);
  return {attribute.text, attribute.error};
}

// 只检查只写入口是否存在，绝不 open/read 命令文件。
void AttributeReader::probe_command(const AttributeSpec &spec) {
  const auto key = spec.device_role + "/" + spec.attribute_path;
  auto &capability = observation_.attribute_capabilities.at(key);
  std::error_code filesystem_error;
  const auto status = std::filesystem::status(role_path(spec.device_role) / spec.attribute_path,
                                              filesystem_error);
  if (!filesystem_error) {
    capability.present = std::filesystem::exists(status);
    capability.reason = *capability.present ? "" : "ENOENT";
  } else if (filesystem_error.value() == ENOENT) {
    capability.present = false;
    capability.reason = "ENOENT";
  } else capability.reason = "attribute_probe_failed";
}

// 按型号清单补齐本轮观察，缺少整个角色时不生成伪读回。
void AttributeReader::read_remaining() {
  for (const auto &spec : attributes_for_model(mapping_.model)) {
    if (role_path(spec.device_role).empty()) continue;
    if (spec.access == AttributeAccess::write_only || spec.read_policy == AttributeReadPolicy::never)
      probe_command(spec); // 只检查入口是否存在，不 open/read 命令文件。
    else read(spec.device_role, spec.attribute_path);
  }
}

// 保留原属性文本，同时附上解析失败原因。
void AttributeReader::record_validation_error(const std::string &key, const Error &error) {
  observation_.attributes.at(key).error = error;
  observation_.attribute_capabilities.at(key).reason = error.code;
}

// 解析键值对，要求八个状态字段完整、唯一且范围正确。
Result<SoundStatus> parse_sound_status(const std::string &status_text) {
  std::istringstream tokens(status_text);
  std::map<std::string, std::int64_t> fields;
  std::string token;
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

} // namespace edgesense
