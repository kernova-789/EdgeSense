#pragma once

#include "domain/operation.hpp"
#include "sensor/iio/device_io.hpp"
#include "sensor/iio/scan.hpp"

#include <atomic>
#include <functional>

namespace edgesense {

// 管理一个端点的协作锁、扫描布局、Buffer 和已解码记录。
class IioSession {
public:
  IioSession(IioDeviceIo &io,
             const DeviceMapping &mapping, DeviceRole role, OperationContext &operation);
  ~IioSession() noexcept;
  IioSession(const IioSession &) = delete;
  IioSession &operator=(const IioSession &) = delete;
  // expected_identity 填上轮观测得到的 sysfs_identity 多行指纹；为空串则跳过进入前预校验。
  std::optional<Error> acquire(const std::string &expected_identity = {});
  // channels 填需启用的扫描字段基本名列表（不含 _en 后缀），例 {"in_accel_x", "in_accel_y", ..., "in_timestamp"}。
  std::optional<Error> configure(const std::vector<std::string> &channels,
      std::size_t length, std::size_t watermark);
  const ScanLayout &layout() const { return layout_; }
  std::optional<Error> start_stream(const std::function<std::optional<Error>()> &before_enable = {});
  std::optional<Error> capture_with_blocking_trigger(std::size_t count,
      const std::atomic<bool> &stopping, std::chrono::steady_clock::time_point deadline,
      std::function<std::optional<Error>()> trigger,
      const std::function<std::optional<Error>(const ScanRecord &)> &accept);
  std::optional<Error> consume_stream(const std::atomic<bool> &stopping,
      const std::function<bool()> &keep_running,
      const std::function<std::optional<Error>(const std::vector<ScanRecord> &, bool idle)> &on_records);
private:
  enum class Phase { idle, acquired, configured, streaming, consumed };
  Phase phase_ = Phase::idle;
  std::optional<Error> verify_identity();
  std::optional<Error> verify_stream_layout();
  void stop_buffer();
  Result<ScanLayout> read_layout() const;
  IioDeviceIo &io_;
  ScanLayout layout_;
  std::size_t read_size_ = 0;
  const DeviceMapping &mapping_; // 本次会话绑定的传感器各角色目录映射。
  // 目标角色对应的 sysfs 实际目录引用（指向 mapping_ 里的 feature/raw/sound_path）；
  // 例 "/sys/devices/platform/serial0/serial0-0/iio:device2"（不是 "/dev/iio:device2" 或角色名）。
  const std::filesystem::path &endpoint_;
  OperationContext &operation_; // 操作阶段与析构清理错误的记录上下文。
  bool ownership_attempted_ = false; // acquire 部分失败时也要释放已取得的资源。
  bool buffer_owned_ = false; // 是否已接管 Buffer；为 true 时析构会调 stop_buffer() 确认停流。
  std::string identity_; // 会话锁定时的 stream_identity 多行指纹（含目录与字符设备 dev:ino:rdev）。
};

} // namespace edgesense
