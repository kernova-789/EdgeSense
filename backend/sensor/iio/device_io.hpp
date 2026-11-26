#pragma once

#include "domain/types.hpp"
#include <atomic>
#include <functional>
#include <thread>

namespace edgesense {

// Read-only sysfs access does not acquire a buffer or open a character device.
class IioSysfs {
public:
  virtual ~IioSysfs() = default;
  virtual Result<std::string> read_text(const std::filesystem::path &path) = 0;
  virtual Result<bool> probe(const std::filesystem::path &path) = 0;
  virtual Result<std::string> sysfs_identity(const DeviceMapping &mapping) = 0;
};

IioSysfs &native_iio_sysfs();

// Capture I/O requires an explicit implementation of every operation it uses.
class IioDeviceIo {
public:
  virtual ~IioDeviceIo() = default;
  virtual Result<std::string> read_text(const std::filesystem::path &path) = 0;
  virtual std::optional<Error> write_text(const std::filesystem::path &path,
                                        const std::string &value) = 0;
  virtual Result<std::vector<std::string>> scan_channels(const std::filesystem::path &device) = 0;
  virtual std::optional<Error> open_stream(const std::filesystem::path &device) = 0;
  virtual Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum_bytes) = 0;
  virtual std::optional<Error> wait_stream(std::chrono::milliseconds timeout) = 0;
  virtual void close_stream() noexcept = 0;
  virtual Result<std::string> stream_identity(const DeviceMapping &mapping) = 0;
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
