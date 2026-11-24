#pragma once

#include "domain/types.hpp"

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
std::string iio_device_name(const std::string &model, DeviceRole role);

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

std::unique_ptr<IioDeviceIo> make_native_iio_io(DeviceRole role);

} // namespace edgesense
