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
  SysfsIo &attributes_;
  IioStream &stream_;
  DeviceAccess &access_;
  const DeviceMapping &mapping_;
  const std::filesystem::path &endpoint_;
  OperationContext &operation_;
  bool ownership_attempted_ = false;
  bool buffer_owned_ = false;
  std::string identity_; // acquire 时从 DeviceAccess::identity 取得的多行身份令牌，例前缀 "父路径\nxyzs"；未取得时为空，不手填。
};

} // namespace edgesense
