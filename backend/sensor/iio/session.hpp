#pragma once

#include "domain/operation.hpp"
#include "sensor/iio/device_io.hpp"

namespace edgesense {

// 管理一个 IIO 端点的资源；通道布局和验收规则由各采集模块决定。
class IioSession {
public:
  IioSession(SysfsIo &attributes, IioStream &stream, DeviceAccess &access,
             const DeviceMapping &mapping, DeviceRole role, OperationContext &operation);
  ~IioSession() noexcept;
  IioSession(const IioSession &) = delete;
  IioSession &operator=(const IioSession &) = delete;
  std::optional<Error> acquire();
  std::optional<Error> verify_identity();
  void claim_buffer() { buffer_owned_ = true; }
  std::optional<Error> open_stream();
  std::optional<Error> enable_buffer();
private:
  void stop_buffer();
  SysfsIo &attributes_; // sysfs 普通文件读写接口，用于检查并启停 buffer/enable 等文本属性。
  IioStream &stream_; // /dev/iio:deviceN 字符设备流接口，用于打开与关闭采样流。
  DeviceAccess &access_; // 物理设备协作锁、目录固定及身份校验接口。
  const DeviceMapping &mapping_; // 本次会话绑定的传感器各角色目录映射。
  // 目标角色对应的 sysfs 实际目录引用（指向 mapping_ 里的 feature/raw/sound_path）；
  // 例 "/sys/devices/platform/serial0/serial0-0/iio:device2"（不是 "/dev/iio:device2" 或角色名）。
  const std::filesystem::path &endpoint_;
  OperationContext &operation_; // 操作阶段与析构清理错误的记录上下文。
  bool ownership_attempted_ = false; // 是否调用过 acquire()；为 true 时析构会调 access_.release() 兜底释放。
  bool buffer_owned_ = false; // 是否已接管 Buffer；为 true 时析构会调 stop_buffer() 确认停流。
  std::string identity_; // acquire 时从 DeviceAccess::identity 取得的多行身份令牌，例前缀 "父路径\nxyzs"；未取得时为空，不手填。
};

} // namespace edgesense
