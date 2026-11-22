#pragma once

#include "domain/types.hpp"

#include <map>
#include <string>

namespace edgesense {

// 驱动接口的访问方式；服务是否允许动作还需要单独检查能力。
enum class AttributeAccess {
  read_only,  // 只读状态或常量。
  read_write, // 可读写设置，日常观察只进行读取。
  write_only // 只写命令，不能当作普通属性读取。
};
// 属性观察的刷新频率，与任务触发互相独立。
enum class AttributeReadPolicy {
  periodic, // 每轮观察读取。
  session,  // 成功后按设备身份缓存。
  slow,     // 成功后低频刷新，当前间隔 30 秒。
  never     // 不读取，只探测命令入口存在性。
};

// 程序启动前就定死的静态约定
// 一项 sysfs 属性的读取约定；不同于保存实际读取结果的 Attribute。
struct AttributeSpec {
  std::string device_role; // 仅 "feature"/"raw"/"sound"；例 "sound"，不是绝对路径，也不是 IIO 的 name。
  std::string attribute_path; // 角色目录内的相对路径，例 "buffer/enable" 或 "scan_elements/in_timestamp_type"；不带 sound/ 前缀。
  AttributeAccess access;     // 驱动对该属性声明的访问方式。
  bool required = false;     // 是否为对应测量或核心状态所必需。
  AttributeReadPolicy read_policy = AttributeReadPolicy::periodic; // 读取调度规则。
};

// 属性键 → 静态规范；组合层提供生命周期覆盖读取器的不可变表。
// 键为 device_role + "/" + attribute_path，例 "sound/buffer/enable"；值如 {"sound", "buffer/enable", AttributeAccess::read_write, false, AttributeReadPolicy::periodic}。
using AttributeProfile = std::map<std::string, AttributeSpec>;

// 一份可跨观察轮次复用的属性读回，不用于代替实时测量。
struct CachedAttribute {
  Attribute attribute; // 保留原文本、读取时间及错误。
  std::chrono::steady_clock::time_point cache_updated_at{}; // 缓存刷新的单调时间。
};

// 每只传感器独立，由其观察线程使用；缓存不会刷新属性真正的读取时间。
class AttributeCache {
public:
  void clear_values() { entries_.clear(); }
  bool empty() const { return entries_.empty(); }

private:
  friend class AttributeReader;
  std::string device_identity_;
  std::string config_revision_;
  std::map<std::string, CachedAttribute> entries_;
};

// 驱动访问方式枚举转为 API 文本。
inline const char *attribute_access_name(AttributeAccess access) {
  switch (access) {
  case AttributeAccess::read_only: return "read";
  case AttributeAccess::read_write: return "readwrite";
  case AttributeAccess::write_only: return "write";
  }
  return "write";
}

// 刷新策略枚举转为 API 文本。
inline const char *attribute_read_policy_name(AttributeReadPolicy policy) {
  switch (policy) {
  case AttributeReadPolicy::periodic: return "periodic";
  case AttributeReadPolicy::session: return "session";
  case AttributeReadPolicy::slow: return "slow";
  case AttributeReadPolicy::never: return "never";
  }
  return "never";
}

} // namespace edgesense
