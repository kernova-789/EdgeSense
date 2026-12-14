#pragma once

#include "domain/types.hpp"
#include <atomic>
#include <functional>
#include <thread>

namespace edgesense {

// 只读 sysfs 访问接口：不获取设备缓冲区，也不打开字符设备。
class IioSysfs {
public:
  virtual ~IioSysfs() = default;
  // 返回去除首尾空白后的属性原文，例 "1"、"2500"、"realtime"。
  virtual Result<std::string> read_text(const std::filesystem::path &path) = 0;
  virtual Result<bool> probe(const std::filesystem::path &path) = 0;
  // 返回由父路径、型号及各角色目录 dev:ino 组成的多行设备指纹，用于检测热拔插或重连替换。
  virtual Result<std::string> sysfs_identity(const DeviceMapping &mapping) = 0;
};

IioSysfs &native_iio_sysfs();

// 采集 I/O 抽象接口：在只读 sysfs 能力之上扩展独占写入、协作锁与字符流操作，
// 且所有继承的只读方法保持纯虚，避免测试替身隐式继承宿主机 sysfs 访问。
class IioDeviceIo : public IioSysfs {
public:
  ~IioDeviceIo() override = default;
  // value 填不含末尾换行的待写属性值，例 "1"、"115200"、"alternating"（实现层自动追加 "\n"）。
  virtual std::optional<Error> write_text(const std::filesystem::path &path,
                                        const std::string &value) = 0;
  // 返回 scan_elements/ 目录下已去掉 "_en" 后缀的扫描通道基本名列表，例 {"in_accel_x", "in_timestamp"}。
  virtual Result<std::vector<std::string>> scan_channels(const std::filesystem::path &device) = 0;
  virtual std::optional<Error> open_stream(const std::filesystem::path &device) = 0;
  virtual Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum_bytes) = 0;
  virtual std::optional<Error> wait_stream(std::chrono::milliseconds timeout) = 0;
  virtual void close_stream() noexcept = 0;
  // 返回在 sysfs_identity 基础上追加字符设备 dev:ino:rdev 的多行会话指纹。
  virtual Result<std::string> stream_identity(const DeviceMapping &mapping) = 0;
  // expected_identity 填上轮观测得到的 sysfs_identity 多行指纹；传空串表示跳过进入前身份预校验。
  virtual std::optional<Error> acquire(const DeviceMapping &mapping, const std::string &expected_identity = {}) = 0;
  virtual void release() noexcept = 0;
};

// RAII 释放 IioDeviceIo 会话所有权，供特征采集与参数下发共用。
class IioOwnershipGuard {
public:
  explicit IioOwnershipGuard(IioDeviceIo &io) noexcept : io_(io) {}
  ~IioOwnershipGuard() noexcept { io_.release(); }
  IioOwnershipGuard(const IioOwnershipGuard &) = delete;
  IioOwnershipGuard &operator=(const IioOwnershipGuard &) = delete;
private:
  IioDeviceIo &io_;
};

// 在独立线程执行阻塞 sysfs 触发写入，由调用线程并行轮询/排空 IIO 流并在析构时 join。
class AsyncDeviceAction {
public:
  explicit AsyncDeviceAction(std::function<std::optional<Error>()> action)
      : worker_([this, action = std::move(action)] {
          try { error_ = action(); }
          catch (const std::exception &error) { error_ = Error{"trigger_failed", error.what()}; }
          catch (...) { error_ = Error{"trigger_failed", "IIO 触发出现未知异常"}; }
          done_.store(true, std::memory_order_release);
        }) {}
  ~AsyncDeviceAction() { if (worker_.joinable()) worker_.join(); }
  AsyncDeviceAction(const AsyncDeviceAction &) = delete;
  AsyncDeviceAction &operator=(const AsyncDeviceAction &) = delete;
  bool done() const noexcept { return done_.load(std::memory_order_acquire); }
  const std::optional<Error> &error() const noexcept { return error_; } // 只在 done() 为 true 后访问。
private:
  std::optional<Error> error_;
  std::atomic<bool> done_{false};
  std::thread worker_;
};

std::unique_ptr<IioDeviceIo> make_native_iio_io(
    DeviceRole role, std::array<bool, 3> locked_roles = {false, false, false});

} // namespace edgesense
