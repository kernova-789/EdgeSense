#pragma once

#include "domain/types.hpp"
#include "sensor/iio/attributes.hpp"

namespace edgesense {

// 一份可跨观察轮次复用的属性读回，不用于代替实时测量。
struct CachedAttribute {
  Attribute attribute; // 保留原文本、读取时间及错误。
  std::chrono::steady_clock::time_point cache_updated_at{}; // 缓存刷新的单调时间。
};

// 每只传感器独立，由其观察线程使用；缓存不会刷新属性真正的读取时间。
struct AttributeCache {
  std::string device_fingerprint; // 缓存自动计算的多行身份文本；格式示意 "父路径\nxyzs\ncfg-9ab7d2\n角色路径:st_dev:inode"；角色缺失标 :missing，不手填。
  std::map<std::string, CachedAttribute> entries; // 键为完整属性键，例 "feature/sensor_baudrate"；值保存该节点的读回和缓存年龄。
};

// 一轮读取上下文：限制可读路径、执行读取频率策略、保存读取与能力记录。
class AttributeReader {
public:
  // Profile 生命周期须覆盖本轮读取；cache 为空时只在本轮缓存。
  // revision 复制 SensorConfig::revision，如 "cfg-9ab7d2"，参与缓存身份；不是驱动的数字 config_version。
  AttributeReader(const DeviceMapping &mapping, const std::string &revision,
                  const AttributeProfile &profile, AttributeObservations &observations, AttributeCache *cache,
                  std::chrono::steady_clock::time_point cache_now);
  // 被删除重载的 std::string 仍指配置修订，如 "cfg-9ab7d2"；此声明只用于禁止借用临时 Profile。
  AttributeReader(const DeviceMapping &, const std::string &, const AttributeProfile &&,
                  AttributeObservations &, AttributeCache *, std::chrono::steady_clock::time_point) = delete;
  // device_role 只填 "feature"/"raw"/"sound"；attribute_path 填角色内相对路径，如 "buffer/enable"，不重复角色前缀。
  // 成功 data 为节点文本，如 read("feature", "sensor_online") 得到 "1"；读取失败返回 Error。
  Result<std::string> read(const std::string &device_role, const std::string &attribute_path,
                           bool fresh = false); // 按清单和频率读取一次。
  // role/path 的格式同 read，如 supports("sound", "sound_capture_status")；只检查型号表，不证明节点已存在。
  bool supports(const std::string &role, const std::string &path) const {
    return profile_.count(role + "/" + path) != 0;
  }
  const AttributeObservations &observations() const { return observations_; }
  std::optional<Error> verify_identity() const;
  void read_remaining(std::optional<DeviceRole> role = std::nullopt); // 补齐本轮其余属性；只写入口只探测存在性。
  // key 是完整属性键，如 "sound/sound_capture_status"；须已读入，保留原文并附加解析错误。
  void record_validation_error(const std::string &key, const Error &error); // 保留原文并登记解析失败。

private:
  // device_role 取 "feature"/"raw"/"sound"，如 "sound"；不是 "ssf_mems_xyzs_sound"。
  const std::filesystem::path &role_path(const std::string &device_role) const; // 角色名转实际目录。
  void probe_command(const AttributeSpec &spec); // 只 stat 命令入口，不打开或读取。
  const DeviceMapping &mapping_; // 本轮固定使用的设备映射。
  const std::string revision_; // 构造时复制的配置修订，例 "cfg-9ab7d2"；用于前后身份核对，不允许本轮改变。
  const std::string initial_identity_; // 构造时自动计算的多行指纹，例 "父路径\nxyzs\ncfg-9ab7d2\n角色路径:1:12345"（格式示意）；与当前指纹整串比较。
  AttributeObservations &observations_; // 当前操作自己的属性读回。
  AttributeCache fallback_cache_; // 调用方未提供跨轮缓存时使用。
  AttributeCache *attribute_cache_; // 实际采用的缓存，由外部或本对象持有。
  std::chrono::steady_clock::time_point cache_reference_time_; // 判断慢速缓存是否到期的时间基准。
  const AttributeProfile &profile_; // 不复制不可变规范，不包含动态读回。
};

} // namespace edgesense
