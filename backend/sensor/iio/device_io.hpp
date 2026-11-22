#pragma once

#include "domain/types.hpp"
#include <memory>
/* 读写iio的文件和流 */
namespace edgesense {

class SysfsIo {
public:
  virtual ~SysfsIo() = default;
  // 成功返回实际节点文本，如 buffer/enable 返回 "0"/"1"；失败返回 Error，不用空串冒充读回。
  virtual Result<std::string> read_text(const std::filesystem::path &path) = 0;
  // 写入必须锚定 acquire 固定的原角色目录；不因 EINTR 或短写重发命令。
  // value 填目标节点接受的文本；例 buffer/enable 为 "0"/"1"，sensor_sound_capture 触发为 "1"，不是属性路径或 JSON。
  virtual std::optional<Error> write_text(const std::filesystem::path &path,
                                        const std::string &value) = 0;
  // 返回扫描字段基本名列表，如 {"in_count0_sound", "in_timestamp"}，不带 _en/_index/_type 后缀。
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
  // 返回自动计算的多行身份令牌；格式示意 "父路径\nxyzs\n角色路径:st_dev:inode\n字符设备号..."；仅整串比较，不手填。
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
