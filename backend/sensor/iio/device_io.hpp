#pragma once

#include "domain/types.hpp"
#include <memory>

namespace edgesense {

class SysfsIo {
public:
  virtual ~SysfsIo() = default;
  virtual Result<std::string> read_text(const std::filesystem::path &path) = 0;
  // 写入必须锚定 acquire 固定的原角色目录；不因 EINTR 或短写重发命令。
  virtual std::optional<Error> write_text(const std::filesystem::path &path,
                                        const std::string &value) = 0;
  virtual Result<std::vector<std::string>> scan_channels(const std::filesystem::path &device) = 0;
};

class IioStream {
public:
  virtual ~IioStream() = default;
  virtual std::optional<Error> open_stream(const std::filesystem::path &device) = 0;
  virtual Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum_bytes) = 0;
  virtual std::optional<Error> wait_stream(std::chrono::milliseconds timeout) = 0;
  virtual void close_stream() noexcept = 0;
};

class DeviceAccess {
public:
  virtual ~DeviceAccess() = default;
  virtual Result<std::string> identity(const DeviceMapping &mapping) = 0;
  virtual std::optional<Error> acquire(const DeviceMapping &mapping) = 0;
  // 幂等释放协作锁与固定目录，包括 acquire 部分失败时已经取得的资源。
  virtual void release() noexcept = 0;
};

// 生产适配器组合三种能力；各处理阶段只依赖它所需要的小接口。
class IioDeviceIo : public SysfsIo, public IioStream, public DeviceAccess {
public:
  ~IioDeviceIo() override = default;
};

std::unique_ptr<IioDeviceIo> make_native_iio_io(DeviceRole role);

} // namespace edgesense
