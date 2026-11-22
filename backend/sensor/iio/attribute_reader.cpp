#include "common/time.hpp"
#include "sensor/iio/attribute_reader.hpp"

#include "common/text.hpp"
#include <cerrno>
#include <limits>
#include <sstream>
#include <sys/stat.h>

namespace edgesense {
namespace {
constexpr auto slow_read_interval = std::chrono::seconds{30};

// 只为发现的端点生成身份。已发现的目录无法核验时，本轮身份未知。
Result<std::string> read_device_identity(const DeviceMapping &mapping) {
  std::ostringstream identity;
  identity << mapping.parent << '\n' << mapping.model;
  for (const auto *path : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path}) {
    identity << '\n' << path->string();
    if (path->empty()) continue;
    struct stat directory_status{};
    if (::stat(path->c_str(), &directory_status) != 0)
      return io_failure<std::string>(path->string(), errno);
    if (!S_ISDIR(directory_status.st_mode))
      return failure<std::string>("device_changed", "IIO 角色路径已不再指向目录");
    identity << ':' << directory_status.st_dev << ':' << directory_status.st_ino;
  }
  return {identity.str(), std::nullopt};
}

} // namespace

// 本轮绑定静态规范和动态记录，设备变化时失效旧缓存。
// revision 复制配置修订，例如 "cfg-9ab7d2"，不填固件版本；规范和映射由外部提供稳定生命周期。
AttributeReader::AttributeReader(const DeviceMapping &mapping, const std::string &revision,
                                 const AttributeProfile &profile, AttributeObservations &observations, AttributeCache *cache,
                                 std::chrono::steady_clock::time_point cache_now)
    : mapping_(mapping), initial_identity_(read_device_identity(mapping)),
      observations_(observations), attribute_cache_(cache ? cache : &fallback_cache_),
      cache_reference_time_(cache_now), profile_(profile) {
  if (!initial_identity_ || attribute_cache_->device_identity_ != *initial_identity_.data ||
      attribute_cache_->config_revision_ != revision) {
    attribute_cache_->device_identity_ = initial_identity_.data.value_or("");
    attribute_cache_->config_revision_ = revision;
    attribute_cache_->clear_values();
  }
  for (const auto &entry : profile_) {
    if (role_path(entry.second.device_role).empty()) {
      auto &attribute = observations_[entry.first];
      attribute.present = false;
      attribute.error = Error{"device_missing", "未发现属性所属的 IIO 设备"};
    }
  }
}

Result<std::string> AttributeReader::verified_device_identity() const {
  if (!initial_identity_) return initial_identity_;
  auto current_identity = read_device_identity(mapping_);
  if (!current_identity) return current_identity;
  if (current_identity.data != initial_identity_.data)
    return failure<std::string>("device_changed", "读取属性期间设备目录身份发生变化");
  return current_identity;
}

// 将 feature/raw/sound 角色映射到实际发现的目录。
// device_role 只用 "feature"/"raw"/"sound"，例如 "sound"；其他文本返回空路径。
const std::filesystem::path &AttributeReader::role_path(const std::string &device_role) const {
  if (device_role == "feature") return mapping_.feature_path;
  if (device_role == "raw") return mapping_.raw_path;
  if (device_role == "sound") return mapping_.sound_path;
  static const std::filesystem::path empty_path;
  return empty_path;
}

// 检查白名单、单轮去重和跨轮刷新策略，再记录文本及支持状态。
// device_role 例 "sound"，attribute_path 例 "buffer/enable"；合成键为 "sound/buffer/enable"；成功文本例 "0"。
Result<std::string> AttributeReader::read(const std::string &device_role,
                                         const std::string &attribute_path, bool fresh) {
  const auto key = device_role + "/" + attribute_path;
  const auto selected = profile_.find(key);
  if (selected == profile_.end())
    return {std::nullopt, Error{"unsupported_attribute", "当前型号未声明此属性"}};
  const auto &spec = selected->second;
  if (spec.access == AttributeAccess::write_only || spec.read_policy == AttributeReadPolicy::never)
    return {std::nullopt, Error{"write_only_attribute", "只写命令不作为属性值读取"}};
  if (role_path(device_role).empty())
    return {std::nullopt, Error{"device_missing", "未发现属性所属的 IIO 设备"}};

  // 一轮内的同一属性只读取一次，包括后面的通道解析再次请求它时。
  const auto previous = observations_.find(key);
  if (!fresh && previous != observations_.end() && !previous->second.read_at.empty())
    return {previous->second.text, previous->second.error};

  Attribute attribute;
  const auto cached = attribute_cache_->entries_.find(key);
  const bool cache_valid = !fresh && cached != attribute_cache_->entries_.end() && cached->second.attribute.text &&
      !cached->second.attribute.error && cache_reference_time_ >= cached->second.cache_updated_at &&
      (spec.read_policy == AttributeReadPolicy::session ||
       (spec.read_policy == AttributeReadPolicy::slow &&
        cache_reference_time_ - cached->second.cache_updated_at < slow_read_interval));
  if (cache_valid) attribute = cached->second.attribute;
  else {
    auto result = read_text_file(role_path(device_role) / attribute_path);
    attribute = {std::move(result.data), utc_now(), std::move(result.error), std::nullopt};
    if (attribute.text) attribute.present = true;
    else if (attribute.error && attribute.error->system_errno == ENOENT) attribute.present = false;
    // 失败不长期缓存，缺失属性恢复后下一轮即可重新确认。
    if (spec.read_policy != AttributeReadPolicy::periodic)
      attribute_cache_->entries_[key] = {attribute, cache_reference_time_};
  }
  observations_.insert_or_assign(key, attribute);
  return {attribute.text, attribute.error};
}

// 只检查只写入口是否存在，绝不 open/read 命令文件。
void AttributeReader::probe_command(const AttributeSpec &spec) {
  const auto key = spec.device_role + "/" + spec.attribute_path;
  auto &attribute = observations_[key];
  std::error_code filesystem_error;
  const auto status = std::filesystem::status(role_path(spec.device_role) / spec.attribute_path,
                                              filesystem_error);
  if (!filesystem_error) {
    attribute.present = std::filesystem::exists(status);
    attribute.error = *attribute.present ? std::nullopt :
        std::optional<Error>(Error::from_errno("探测 " + key, ENOENT));
  } else if (filesystem_error.value() == ENOENT) {
    attribute.present = false;
    attribute.error = Error::from_errno("探测 " + key, ENOENT);
  } else {
    attribute.present.reset();
    attribute.error = Error::from_errno("探测 " + key, filesystem_error.value(), "attribute_probe_failed");
  }
}

// 按型号清单补齐本轮观察，缺少整个角色时不生成伪读回。
void AttributeReader::read_remaining(std::optional<DeviceRole> role) {
  for (const auto &entry : profile_) {
    const auto &spec = entry.second;
    if (role && spec.device_role != device_role_name(*role)) continue;
    if (role_path(spec.device_role).empty()) continue;
    if (spec.access == AttributeAccess::write_only || spec.read_policy == AttributeReadPolicy::never)
      probe_command(spec); // 只检查入口是否存在，不 open/read 命令文件。
    else read(spec.device_role, spec.attribute_path);
  }
}

// 保留原属性文本，同时附上解析失败原因。
// key 例 "sound/sound_capture_status"；只给已记录属性附加错误，原文和读取时间仍保留。
void AttributeReader::record_validation_error(const std::string &key, const Error &error) {
  observations_.at(key).error = error;
}

} // namespace edgesense
