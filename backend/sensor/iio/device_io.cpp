#include "sensor/iio/device_io.hpp"
#include "sensor/catalog/catalog.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace edgesense {

namespace fs = std::filesystem;

namespace {
Result<std::string> read_device_identity(const DeviceMapping &mapping,
    const std::function<bool(const fs::path &, const struct stat &)> &matches_pinned = {}) {
  std::ostringstream identity;
  identity << mapping.parent << '\n' << mapping.model;
  for (const auto role : device_roles) {
    const auto &path = role_path(mapping, role);
    identity << '\n' << path.string();
    if (path.empty()) continue;
    struct stat entry{};
    std::error_code error;
    const auto canonical = fs::canonical(path, error);
    if (error || canonical.parent_path().string() != mapping.parent ||
        ::stat(path.c_str(), &entry) || !S_ISDIR(entry.st_mode) ||
        (matches_pinned && !matches_pinned(path, entry)))
      return failure<std::string>("device_changed", "IIO 角色目录或物理父路径发生变化");
    const auto name = native_iio_sysfs().read_text(path / "name");
    if (!name || *name.data != iio_device_name(mapping.model, role))
      return failure<std::string>("device_changed", "IIO 角色名称发生变化");
    identity << ':' << entry.st_dev << ':' << entry.st_ino;
  }
  return {identity.str(), std::nullopt};
}

} // namespace

namespace {

// 连临时写属性和尚未插入目录表的 fd 也立即取得所有权，异常不会泄漏。
class FileDescriptor {
public:
  explicit FileDescriptor(int fd = -1) noexcept : fd_(fd) {}
  ~FileDescriptor() { reset(); }
  FileDescriptor(const FileDescriptor &) = delete;
  FileDescriptor &operator=(const FileDescriptor &) = delete;
  FileDescriptor(FileDescriptor &&other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
  FileDescriptor &operator=(FileDescriptor &&other) noexcept {
    if (this != &other) {
      reset(other.fd_);
      other.fd_ = -1;
    }
    return *this;
  }
  int get() const noexcept { return fd_; }
  explicit operator bool() const noexcept { return fd_ >= 0; }
  void reset(int fd = -1) noexcept { if (fd_ >= 0) ::close(fd_); fd_ = fd; }
private:
  int fd_;
};

Error io_error(const std::string &context, int number = errno) {
  return Error::from_errno(context, number, "capture_io_error");
}

// filename 填纯锁文件名（不含目录前缀），例 "edgesense-iio-1234567890.lock"。
Result<FileDescriptor> open_lock_file(const std::string &filename) {
  const auto try_dir = [&](const fs::path &dir, bool create_dir) -> Result<FileDescriptor> {
    if (create_dir) {
      ::mkdir(dir.c_str(), 0700);
      struct stat dir_st{};
      if (::lstat(dir.c_str(), &dir_st) != 0)
        return failure<FileDescriptor>(io_error("检查设备协作锁目录"));
      if (!S_ISDIR(dir_st.st_mode) || dir_st.st_uid != ::geteuid())
        return failure<FileDescriptor>("invalid_device_lock", "协作锁目录权限或归属无效");
    }
    const auto full = dir / filename;
    FileDescriptor fd(::open(full.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (!fd) return failure<FileDescriptor>(io_error("打开设备协作锁", errno));
    return {std::move(fd), std::nullopt};
  };

  if (const char *custom = std::getenv("EDGESENSE_LOCK_DIR"); custom && *custom != '\0') {
    const fs::path custom_dir(custom);
    if (!custom_dir.is_absolute())
      return failure<FileDescriptor>("invalid_device_lock", "EDGESENSE_LOCK_DIR 必须为绝对路径");
    return try_dir(custom_dir, true);
  }

  auto primary = try_dir("/run/lock", false);
  if (primary) return primary;
  const int err = primary.error ? primary.error->system_errno : 0;
  if (err != EACCES && err != ENOENT && err != EROFS) return primary;
  return try_dir("/tmp/edgesense-lock-" + std::to_string(::geteuid()), true);
}

// 真实 Linux IIO 适配器；持有协作锁、原目录 fd 和IIO流 fd。
class NativeIioIo final : public IioDeviceIo {
public:
  NativeIioIo(DeviceRole role, std::array<bool, 3> locked_roles)
      : role_(role), locked_roles_(locked_roles) {
    locked_roles_[role_ordinal(role)] = true;
  }
  ~NativeIioIo() override {
    close_stream();
    release();
  }
  Result<std::string> read_text(const fs::path &path) override {
    const auto fd = open_attribute(path, O_RDONLY | O_NONBLOCK);
    if (!fd) return failure<std::string>(*fd.error);
    // 统一在 IIO sysfs 适配层兼容旧内核 "\n\0" 结尾，无需按属性名特判。
    return read_text_fd(fd.data->get(), path, TextTermination::newline_then_nul);
  }

  Result<bool> probe(const fs::path &path) override {
    const auto parent = resolve_attribute_parent(path);
    if (!parent) {
      if (parent.error && (parent.error->system_errno == ENOENT || parent.error->system_errno == ENOTDIR))
        return {false, std::nullopt};
      return failure<bool>(*parent.error);
    }
    struct stat entry{};
    if (::fstatat(parent.data->dir_fd, parent.data->filename.c_str(), &entry, AT_SYMLINK_NOFOLLOW) == 0)
      return {true, std::nullopt};
    const int saved_errno = errno;
    if (saved_errno == ENOENT || saved_errno == ENOTDIR) return {false, std::nullopt};
    return failure<bool>(Error::from_errno("探测 " + path.string(), saved_errno, "attribute_probe_failed"));
  }

  Result<std::string> sysfs_identity(const DeviceMapping &mapping) override {
    return read_device_identity(mapping, [&](const auto &path, const auto &current) {
      if (role_directory_fds_.empty()) return true;
      const auto pinned = role_directory_fds_.find(path);
      struct stat original{};
      return pinned != role_directory_fds_.end() && ::fstat(pinned->second.get(), &original) == 0 &&
          original.st_dev == current.st_dev && original.st_ino == current.st_ino;
    });
  }

  void release() noexcept override {
    role_directory_fds_.clear();
    device_lock_fds_.clear();
  }

  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    const auto fd = open_attribute(path, O_WRONLY);
    if (!fd) return fd.error;
    const auto payload = value + "\n";
    const auto written = ::write(fd.data->get(), payload.data(), payload.size());
    const int saved_errno = errno;
    // 有副作用的写不能因 EINTR 或短写重发；结果不确认即失败并收尾。
    if (written < 0) return io_error("写属性 " + path.string(), saved_errno);
    if (static_cast<std::size_t>(written) != payload.size())
      return Error{"short_attribute_write", "属性写入不完整，未重试"};
    return std::nullopt;
  }

  Result<std::vector<std::string>> scan_channels(const fs::path &device_path) override {
    std::error_code error;
    std::vector<std::string> names;
    fs::directory_iterator iterator(device_path / "scan_elements", error);
    if (error) return failure<std::vector<std::string>>(io_error("读取扫描目录", error.value()));
    for (; iterator != fs::directory_iterator{}; iterator.increment(error)) {
      const auto name = iterator->path().filename().string();
      if (name.size() > 3 && name.compare(name.size() - 3, 3, "_en") == 0)
        names.push_back(name.substr(0, name.size() - 3));
      if (names.size() > 128) return failure<std::vector<std::string>>("invalid_scan_layout", "扫描通道超过上限");
    }
    if (error) return failure<std::vector<std::string>>(io_error("遍历扫描目录", error.value()));
    std::sort(names.begin(), names.end());
    return {std::move(names), std::nullopt};
  }

  Result<std::string> stream_identity(const DeviceMapping &mapping) override {
    const auto base_identity = sysfs_identity(mapping);
    if (!base_identity) return base_identity;
    std::ostringstream identity;
    identity << *base_identity.data;
    const auto device = device_number(role_path(mapping, role_));
    if (!device) return failure<std::string>(*device.error);
    struct stat character{};
    const auto path = character_path(role_path(mapping, role_));
    if (::lstat(path.c_str(), &character) || !S_ISCHR(character.st_mode) ||
        character.st_rdev != *device.data)
      return failure<std::string>("invalid_iio_device", "IIO字符设备与 sysfs dev 不匹配");
    if (stream_fd_) {
      struct stat opened{};
      if (::fstat(stream_fd_.get(), &opened) || opened.st_dev != character.st_dev ||
          opened.st_ino != character.st_ino || opened.st_rdev != character.st_rdev)
        return failure<std::string>("device_changed", "已打开的字符流不再属于当前端点");
    }
    identity << '\n' << character.st_dev << ':' << character.st_ino << ':' << character.st_rdev;
    return {identity.str(), std::nullopt};
  }

  // 先校验身份，再按固定角色顺序（feature → raw → sound）持有物理设备协作锁并固定角色目录。
  std::optional<Error> acquire(const DeviceMapping &mapping, const std::string &expected_identity) override {
    endpoint_ = role_path(mapping, role_);
    if (endpoint_.empty()) return Error{"device_missing", "未发现请求的 IIO 端点"};
    for (std::size_t idx = 0; idx < device_roles.size(); ++idx) {
      if (locked_roles_[idx] && role_path(mapping, device_roles[idx]).empty())
        return Error{"device_missing", "未发现需要锁定的目标 IIO 端点"};
    }
    if (!expected_identity.empty()) {
      const auto actual = sysfs_identity(mapping);
      if (!actual || *actual.data != expected_identity)
        return Error{"device_changed", "进入会话前设备身份已变化"};
    }
    const auto verified = stream_identity(mapping);
    if (!verified) return verified.error;

    for (std::size_t idx = 0; idx < device_roles.size(); ++idx) {
      if (!locked_roles_[idx]) continue;
      const auto target_role = device_roles[idx];
      std::uint64_t hash = 1469598103934665603ULL;
      for (const auto byte : mapping.parent + "/" + device_role_name(target_role)) {
        hash ^= static_cast<unsigned char>(byte);
        hash *= 1099511628211ULL;
      }
      auto lock_fd = open_lock_file("edgesense-iio-" + std::to_string(hash) + ".lock");
      if (!lock_fd) return lock_fd.error;
      struct stat lock{};
      if (::fstat(lock_fd.data->get(), &lock) || !S_ISREG(lock.st_mode) ||
          lock.st_uid != ::geteuid() || lock.st_nlink != 1)
        return Error{"invalid_device_lock", "设备协作锁身份无效"};
      if (::flock(lock_fd.data->get(), LOCK_EX | LOCK_NB))
        return Error{"device_busy", "另一服务持有该物理设备", errno};
      device_lock_fds_.push_back(std::move(*lock_fd.data));
    }

    for (const auto *role : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path}) {
      if (role->empty()) continue;
      FileDescriptor fd(::open(role->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
      if (!fd) return io_error("固定 IIO 角色目录");
      struct stat pinned{}, current{};
      if (::fstat(fd.get(), &pinned) || ::stat(role->c_str(), &current) ||
          pinned.st_dev != current.st_dev || pinned.st_ino != current.st_ino)
        return Error{"device_changed", "固定 IIO 目录期间设备已替换"};
      role_directory_fds_.emplace(*role, std::move(fd));
    }
    if (const auto current = stream_identity(mapping); !current || *current.data != *verified.data ||
        (!expected_identity.empty() && current.data->compare(0, expected_identity.size() + 1, expected_identity + '\n') != 0))
      return Error{"device_changed", "取得所有权期间 IIO 设备身份发生变化"};
    return std::nullopt;
  }

  std::optional<Error> open_stream(const fs::path &device_path) override {
    if (device_path != endpoint_ || role_directory_fds_.empty())
      return Error{"device_not_owned", "流端点不属于当前 IIO 会话"};
    const auto expected = device_number(device_path);
    if (!expected) return expected.error;
    stream_fd_.reset(::open(character_path(device_path).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
    if (!stream_fd_) return io_error("打开IIO字符设备");
    struct stat file_status{};
    if (::fstat(stream_fd_.get(), &file_status) || !S_ISCHR(file_status.st_mode) || file_status.st_rdev != *expected.data) {
      close_stream();
      return Error{"invalid_iio_device", "打开的IIO字符设备身份不匹配"};
    }
    return std::nullopt;
  }

  Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum_bytes) override {
    std::vector<std::uint8_t> bytes(maximum_bytes);
    ssize_t count;
    unsigned interruptions = 0;
    do { count = ::read(stream_fd_.get(), bytes.data(), bytes.size()); }
    while (count < 0 && errno == EINTR && ++interruptions < 8);
    if (count < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        return {std::vector<std::uint8_t>{}, std::nullopt};
      return io_failure<std::vector<std::uint8_t>>("读取IIO buffer");
    }
    if (count == 0) return failure<std::vector<std::uint8_t>>("iio_eof", "IIO字符设备提前结束");
    bytes.resize(static_cast<std::size_t>(count));
    return {std::move(bytes), std::nullopt};
  }

  std::optional<Error> wait_stream(std::chrono::milliseconds timeout) override {
    struct pollfd descriptor{stream_fd_.get(), POLLIN, 0};
    const int result = ::poll(&descriptor, 1, static_cast<int>(timeout.count()));
    if (result < 0 && errno != EINTR) return io_error("等待IIO buffer");
    if (result > 0 && (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)))
      return Error{"iio_poll_error", "IIO buffer 已移除或报告异常"};
    return std::nullopt;
  }

  void close_stream() noexcept override {
    stream_fd_.reset();
  }
private:
  struct AttributeParent {
    FileDescriptor owned_dir;
    int dir_fd = -1;
    std::string filename;
  };

  Result<AttributeParent> resolve_attribute_parent(const fs::path &path) const {
    if (role_directory_fds_.empty())
      return failure<AttributeParent>("device_not_owned", "未取得 IIO 设备所有权");
    for (const auto &[path_root, pinned] : role_directory_fds_) {
      const auto relative = path.lexically_relative(path_root);
      if (relative.empty() || *relative.begin() == "..") continue;
      FileDescriptor subdirectory;
      int directory = pinned.get();
      for (const auto &component : relative.parent_path()) {
        if (component == "." || component == "..")
          return failure<AttributeParent>("invalid_attribute_path", "IIO 属性路径包含相对跳转");
        const int next = ::openat(directory, component.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) return failure<AttributeParent>(io_error("打开 IIO 属性目录 " + path.string()));
        subdirectory.reset(next);
        directory = subdirectory.get();
      }
      const auto filename = relative.filename();
      if (filename.empty() || filename == "." || filename == "..")
        return failure<AttributeParent>("invalid_attribute_path", "IIO 属性路径缺少有效文件名");
      return {AttributeParent{std::move(subdirectory), directory, filename.string()}, std::nullopt};
    }
    return failure<AttributeParent>("invalid_attribute_path", "属性路径不属于固定的 IIO 目录");
  }

  Result<FileDescriptor> open_attribute(const fs::path &path, int flags) const {
    const auto parent = resolve_attribute_parent(path);
    if (!parent) return failure<FileDescriptor>(*parent.error);
    FileDescriptor fd(::openat(parent.data->dir_fd, parent.data->filename.c_str(), flags | O_CLOEXEC | O_NOFOLLOW));
    if (!fd) return failure<FileDescriptor>(io_error("打开 IIO 属性 " + path.string()));
    return {std::move(fd), std::nullopt};
  }

  static fs::path character_path(const fs::path &device_path) { return fs::path("/dev") / device_path.filename(); }

  Result<dev_t> device_number(const fs::path &device_path) {
    const auto name = device_path.filename().string();
    constexpr std::size_t prefix_size = 10; // "iio:device"
    if (name.rfind("iio:device", 0) != 0 || name.size() <= prefix_size ||
        !std::all_of(name.begin() + prefix_size, name.end(), [](unsigned char character) {
          return character >= '0' && character <= '9';
        })) return failure<dev_t>("invalid_iio_device", "IIO目录不是标准 IIO 设备节点名");
    const auto path = device_path / "dev";
    const auto device_number_text = role_directory_fds_.empty() ? native_iio_sysfs().read_text(path) : read_text(path);
    if (!device_number_text) return failure<dev_t>(*device_number_text.error);
    const auto separator = device_number_text.data->find(':');
    if (separator == std::string::npos) return failure<dev_t>("invalid_iio_device", "sysfs dev 格式无效");
    const auto major_number = parse_integer(device_number_text.data->substr(0, separator));
    const auto minor_number = parse_integer(device_number_text.data->substr(separator + 1));
    if (!major_number || !minor_number || *major_number.data < 0 || *minor_number.data < 0 ||
        *major_number.data > std::numeric_limits<unsigned>::max() || *minor_number.data > std::numeric_limits<unsigned>::max())
      return failure<dev_t>("invalid_iio_device", "sysfs dev 主次设备号无效");
    return {::makedev(static_cast<unsigned>(*major_number.data), static_cast<unsigned>(*minor_number.data)), std::nullopt};
  }

  DeviceRole role_;
  std::array<bool, 3> locked_roles_;
  fs::path endpoint_;
  std::vector<FileDescriptor> device_lock_fds_;
  FileDescriptor stream_fd_;
  std::map<fs::path, FileDescriptor> role_directory_fds_;
};

} // namespace

std::unique_ptr<IioDeviceIo> make_native_iio_io(DeviceRole role, std::array<bool, 3> locked_roles) {
  return std::make_unique<NativeIioIo>(role, locked_roles);
}

namespace {
class NativeIioSysfs final : public IioSysfs {
public:
  Result<std::string> read_text(const fs::path &path) override {
    // 与 NativeIioIo 保持一致的 IIO sysfs 文本读取规则。
    return read_text_file(path, TextTermination::newline_then_nul);
  }

  Result<bool> probe(const fs::path &path) override {
    std::error_code error;
    const auto status = fs::status(path, error);
    if (error && error.value() != ENOENT)
      return failure<bool>(Error::from_errno("探测 " + path.string(), error.value(), "attribute_probe_failed"));
    return {fs::exists(status), std::nullopt};
  }

  Result<std::string> sysfs_identity(const DeviceMapping &mapping) override {
    return read_device_identity(mapping);
  }
};
} // namespace

IioSysfs &native_iio_sysfs() {
  static NativeIioSysfs sysfs;
  return sysfs;
}

} // namespace edgesense
