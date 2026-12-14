#pragma once

#include "domain/operation.hpp"
#include "sensor/iio/device_io.hpp"
#include "sensor/catalog/catalog.hpp"
#include <functional>

namespace edgesense {

// 每只传感器独立，由其观察线程使用；缓存不会刷新属性真正的读取时间。
class AttributeCache {
public:
  void clear_values() { entries_.clear(); }
  bool empty() const { return entries_.empty(); }

private:
  friend class AttributeReader;
  std::string device_identity_; // 缓存绑定时的 sysfs_identity 多行指纹；设备重连变化后自动清空 entries_。
  std::string config_revision_; // 缓存绑定时的 SensorConfig::revision，例 "cfg-9ab7d2"；配置修订变化后清空 entries_。
  std::map<std::string, Attribute> entries_; // 键为完整属性键（例 "feature/name"、"raw/in_accel_x_scale"），仅缓存 Policy::session 静态属性。
};

// slow 项会争用驱动串口锁，周期线程只读 telemetry。
enum class AttributeScope { telemetry, control };

// 一轮读取上下文：限制可读路径、执行读取频率策略、保存读取与能力记录。
class AttributeReader {
public:
  // Profile 生命周期须覆盖本轮读取；cache 为空时只在本轮缓存。
  // revision 复制 SensorConfig::revision，如 "cfg-9ab7d2"，用于配置变化后刷新缓存；不是驱动的数字 config_version。
  AttributeReader(const DeviceMapping &mapping, const std::string &revision,
                  const AttributeProfile &profile, AttributeObservations &observations, AttributeCache *cache,
                  IioSysfs &sysfs = native_iio_sysfs());
  // 被删除重载的 std::string 仍指配置修订，如 "cfg-9ab7d2"；此声明只用于禁止借用临时 Profile。
  AttributeReader(const DeviceMapping &, const std::string &, const AttributeProfile &&,
                  AttributeObservations &, AttributeCache *, IioSysfs & = native_iio_sysfs()) = delete;
  // device_role 只填 "feature"/"raw"/"sound"；attribute_path 填角色内相对路径，如 "buffer/enable"，不重复角色前缀。
  // 成功 data 为节点文本，如 read("feature", "sensor_online") 得到 "1"；读取失败返回 Error。
  Result<std::string> read(DeviceRole role, const std::string &attribute_path,
                           bool fresh = false); // 按清单和频率读取一次。
  // role/path 的格式同 read，如 supports("sound", "sound_capture_status")；只检查型号表，不证明节点已存在。
  bool supports(DeviceRole role, const std::string &path) const {
    return profile_.count(attribute_key(role, path)) != 0;
  }
  Result<AcquisitionSnapshot> acquisition_snapshot();
  // 复核本轮首尾设备目录身份一致后返回 sysfs_identity 多行指纹，变化则返回 device_changed。
  Result<std::string> verified_device_identity() const;
  bool read_remaining(AttributeScope scope,
                      const std::function<bool()> &should_abort = {}); // 补齐本轮其余属性；只写入口只探测存在性，返回 false 表示中途按请求中止。
  // key 是完整属性键，如 "sound/sound_capture_status"；须已读入，保留原文并附加解析错误。
  void record_validation_error(const std::string &key, const Error &error); // 保留原文并登记解析失败。

private:
  // device_role 取 "feature"/"raw"/"sound"，如 "sound"；不是 "ssf_mems_xyzs_sound"。
  void probe_command(const AttributeSpec &spec); // 只 stat 命令入口，不打开或读取。
  IioSysfs &sysfs_;
  const DeviceMapping &mapping_; // 本轮固定使用的设备映射。
  const Result<std::string> initial_identity_; // 本轮开始时记录的 sysfs_identity 多行指纹。
  AttributeObservations &observations_; // 当前操作自己的属性读回。
  AttributeCache fallback_cache_; // 调用方未提供跨轮缓存时使用。
  AttributeCache *attribute_cache_; // 实际采用的缓存，由外部或本对象持有。
  const AttributeProfile &profile_; // 不复制不可变规范，不包含动态读回。
};

// text 为空格分隔的 key=value 状态行，例 "connection=ready route=feature busy=1 ..."；返回键→值映射表。
std::optional<std::map<std::string, std::string>> parse_status_fields(const std::string &text);
// text 来自 feature/sensor_acquisition_status 原文，例 "connection=ready route=none busy=0 ... feature_valid=1"。
Result<AcquisitionState> parse_acquisition_state(const std::string &text);
// text 为读取 sensor_acquisition_status 得到的 Result<std::string> 原文。
Result<AcquisitionSnapshot> decode_acquisition_snapshot(const Result<std::string> &text);

} // namespace edgesense
