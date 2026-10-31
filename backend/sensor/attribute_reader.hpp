#pragma once

#include "domain/types.hpp"
#include "sensor/attributes.hpp"

namespace edgesense {

// 一份可跨观察轮次复用的属性读回，不用于代替实时测量。
struct CachedAttribute {
  Attribute attribute; // 保留原文本、读取时间及错误。
  std::chrono::steady_clock::time_point cache_updated_at{}; // 缓存刷新的单调时间。
};

// 每只传感器独立，由其观察线程使用；缓存不会刷新属性真正的读取时间。
struct AttributeCache {
  std::string device_fingerprint; // 父路径、型号、修订和角色目录 inode 组成的指纹。
  std::map<std::string, CachedAttribute> entries; // 属性键 → 可复用读回。
};

// 一轮读取上下文：限制可读路径、执行读取频率策略、保存读取与能力记录。
class AttributeReader {
public:
  // 绑定本轮观察，检查设备指纹并准备支持状态；cache 为空时只在本轮缓存。
  AttributeReader(const DeviceMapping &mapping, const std::string &revision,
                  Observation &observation, AttributeCache *cache,
                  std::chrono::steady_clock::time_point cache_now);
  Result<std::string> read(const std::string &device_role, const std::string &attribute_path); // 按清单和频率读取一次。
  void read_remaining(); // 补齐本轮其余属性；只写入口只探测存在性。
  void record_validation_error(const std::string &key, const Error &error); // 保留原文并登记解析失败。

private:
  const std::filesystem::path &role_path(const std::string &device_role) const; // 角色名转实际目录。
  void probe_command(const AttributeSpec &spec); // 只 stat 命令入口，不打开或读取。
  const DeviceMapping &mapping_; // 本轮固定使用的设备映射。
  Observation &observation_;    // 读取和能力记录写入此观察对象。
  AttributeCache fallback_cache_; // 调用方未提供跨轮缓存时使用。
  AttributeCache *attribute_cache_; // 实际采用的缓存，由外部或本对象持有。
  std::chrono::steady_clock::time_point cache_reference_time_; // 判断慢速缓存是否到期的时间基准。
  std::map<std::string, const AttributeSpec *> attribute_specs_by_key_; // 当前型号的属性键 → 描述。
};

// 严格解析声音状态的八个必需字段，拒绝缺失、重复和越界值。
Result<SoundStatus> parse_sound_status(const std::string &status_text);

} // namespace edgesense
