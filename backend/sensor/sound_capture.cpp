#include "sensor/sound_capture.hpp"

#include "sensor/iio_scan.hpp"
#include "sensor/sensor.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <thread>
#include <unistd.h>

namespace edgesense {
namespace {
namespace fs = std::filesystem;

// 保存系统错误编号，并附上当前 I/O 操作的说明。
Error io_error(const std::string &context, int number = errno) {
  return {number == EINTR ? "EINTR" : number == ENODEV ? "ENODEV" :
          number == EBUSY ? "EBUSY" : "capture_io_error",
          context + ": " + std::error_code(number, std::generic_category()).message(), number};
}

// 真实 Linux IIO 适配器；持有协作锁、原目录 fd 和声音流 fd。
class NativeSoundIo final : public SoundDeviceIo {
public:
  // 自动关闭声音流、角色目录和协作锁描述符。
  ~NativeSoundIo() override {
    close_stream();
    for (const auto &entry : role_directory_fds_) ::close(entry.second);
    if (device_lock_fd_ >= 0) ::close(device_lock_fd_);
  }
  // 复用有长度和文本校验的属性读取。
  Result<std::string> read_text(const fs::path &path) override { return read_attribute(path); }
  // 相对已固定的角色目录写入一次，避免路径替换导致写错设备。
  std::optional<Error> write_text(const fs::path &path, const std::string &value) override {
    int fd = -1;
    for (const auto &role : role_directory_fds_) {
      const auto relative = path.lexically_relative(role.first);
      if (!relative.empty() && *relative.begin() != "..") {
        // 持有原目录 fd，路径重编号/替换不会把写重定向到新设备。
        fd = ::openat(role.second, relative.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        break;
      }
    }
    if (fd < 0 && role_directory_fds_.empty())
      return Error{"device_not_owned", "未取得 IIO 设备所有权，不允许写入"};
    if (fd < 0) return io_error("打开写属性 " + path.string());
    const auto payload = value + "\n";
    const auto written = ::write(fd, payload.data(), payload.size());
    const int saved_errno = errno;
    ::close(fd);
    // 有副作用的写不能因 EINTR 或短写重发；结果不确认即失败并收尾。
    if (written < 0) return io_error("写属性 " + path.string(), saved_errno);
    if (static_cast<std::size_t>(written) != payload.size())
      return Error{"short_attribute_write", "属性写入不完整，未重试"};
    return std::nullopt;
  }
  // 枚举有限的扫描开关名称，返回去掉 _en 的字段名。
  Result<std::vector<std::string>> scan_channels(const fs::path &sound_device_path) override {
    std::error_code error;
    std::vector<std::string> names;
    fs::directory_iterator iterator(sound_device_path / "scan_elements", error);
    if (error) return {std::nullopt, io_error("读取扫描目录", error.value())};
    for (; iterator != fs::directory_iterator{}; iterator.increment(error)) {
      if (error) return {std::nullopt, io_error("遍历扫描目录", error.value())};
      const auto name = iterator->path().filename().string();
      if (name.size() > 3 && name.compare(name.size() - 3, 3, "_en") == 0)
        names.push_back(name.substr(0, name.size() - 3));
      if (names.size() > 128) return {std::nullopt, Error{"invalid_scan_layout", "扫描通道超过上限"}};
    }
    if (error) return {std::nullopt, io_error("遍历扫描目录", error.value())};
    std::sort(names.begin(), names.end());
    return {std::move(names), std::nullopt};
  }
  // 复核父路径、角色名、inode 和字符设备号，形成当前身份指纹。
  Result<std::string> identity(const DeviceMapping &mapping) override {
    std::ostringstream identity;
    identity << mapping.parent << '\n' << mapping.model;
    for (const auto &role : std::array<std::pair<const fs::path *, std::string>, 3>{{
        {&mapping.feature_path, "ssf_mems_" + mapping.model},
        {&mapping.raw_path, "ssf_mems_" + mapping.model + "_raw"},
        {&mapping.sound_path, "ssf_mems_" + mapping.model + "_sound"}}}) {
      if (role.first->empty()) continue;
      struct stat file_status{};
      if (::stat(role.first->c_str(), &file_status) || !S_ISDIR(file_status.st_mode))
        return {std::nullopt, Error{"device_changed", "IIO 角色目录已移除或替换"}};
      std::error_code error;
      const auto actual = fs::canonical(*role.first, error);
      if (error || actual.parent_path().string() != mapping.parent)
        return {std::nullopt, Error{"device_changed", "IIO 角色的物理父路径不匹配"}};
      const auto name = read_attribute(*role.first / "name");
      if (!name || *name.data != role.second)
        return {std::nullopt, Error{"device_changed", "IIO 角色名称不匹配"}};
      identity << '\n' << actual.string() << ':' << file_status.st_dev << ':' << file_status.st_ino;
    }
    const auto device = device_number(mapping.sound_path);
    if (!device) return {std::nullopt, device.error};
    struct stat character{};
    const auto path = character_path(mapping.sound_path);
    if (::lstat(path.c_str(), &character) || !S_ISCHR(character.st_mode) ||
        character.st_rdev != *device.data)
      return {std::nullopt, Error{"invalid_iio_device", "声音字符设备与 sysfs dev 不匹配"}};
    identity << '\n' << character.st_dev << ':' << character.st_ino << ':' << character.st_rdev;
    return {identity.str(), std::nullopt};
  }
  // 先校验身份，再持有物理设备协作锁并固定角色目录。
  std::optional<Error> acquire(const DeviceMapping &mapping) override {
    const auto verified = identity(mapping);
    if (!verified) return verified.error;
    // 协作锁按实际父路径共享；外部工具仍须遵守同一锁与运维约定。
    std::uint64_t hash = 1469598103934665603ULL;
    for (const auto byte : mapping.parent) { hash ^= static_cast<unsigned char>(byte); hash *= 1099511628211ULL; }
    const auto lock_path = "/run/lock/edgesense-sound-" + std::to_string(hash) + ".lock";
    device_lock_fd_ = ::open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (device_lock_fd_ < 0) return io_error("打开设备协作锁");
    struct stat lock{};
    if (::fstat(device_lock_fd_, &lock) || !S_ISREG(lock.st_mode) || lock.st_uid != ::geteuid() || lock.st_nlink != 1)
      return Error{"invalid_device_lock", "设备协作锁身份无效"};
    if (::flock(device_lock_fd_, LOCK_EX | LOCK_NB)) return Error{"device_busy", "另一服务持有该物理设备", errno};
    for (const auto *role : {&mapping.feature_path, &mapping.raw_path, &mapping.sound_path}) {
      if (role->empty()) continue;
      const int fd = ::open(role->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
      if (fd < 0) return io_error("固定 IIO 角色目录");
      role_directory_fds_.emplace(*role, fd);
    }
    if (const auto current = identity(mapping); !current || *current.data != *verified.data)
      return Error{"device_changed", "取得所有权期间 IIO 设备身份发生变化"};
    return std::nullopt;
  }
  // 非阻塞打开声音字符设备，并复核打开后设备号。
  std::optional<Error> open_stream(const fs::path &sound_device_path) override {
    const auto expected = device_number(sound_device_path);
    if (!expected) return expected.error;
    sound_stream_fd_ = ::open(character_path(sound_device_path).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (sound_stream_fd_ < 0) return io_error("打开声音字符设备");
    struct stat file_status{};
    if (::fstat(sound_stream_fd_, &file_status) || !S_ISCHR(file_status.st_mode) || file_status.st_rdev != *expected.data) {
      close_stream();
      return Error{"invalid_iio_device", "打开的声音字符设备身份不匹配"};
    }
    return std::nullopt;
  }
  // 有界读取扫描字节；EAGAIN 表示暂时排空，其他失败保留原因。
  Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum_bytes) override {
    std::vector<std::uint8_t> bytes(maximum_bytes);
    ssize_t count;
    unsigned interruptions = 0;
    // 读取没有触发副作用，可以重试 EINTR；不能把中断当成已经排空。
    do { count = ::read(sound_stream_fd_, bytes.data(), bytes.size()); }
    while (count < 0 && errno == EINTR && ++interruptions < 8);
    if (count < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        return {std::vector<std::uint8_t>{}, std::nullopt};
      return {std::nullopt, io_error("读取声音 IIO buffer")};
    }
    if (count == 0) return {std::nullopt, Error{"iio_eof", "声音字符设备提前结束"}};
    bytes.resize(static_cast<std::size_t>(count));
    return {std::move(bytes), std::nullopt};
  }
  // 等待 POLLIN，设备移除或异常时报告错误。
  std::optional<Error> wait_stream(std::chrono::milliseconds timeout) override {
    struct pollfd descriptor{sound_stream_fd_, POLLIN, 0};
    const int result = ::poll(&descriptor, 1, static_cast<int>(timeout.count()));
    if (result < 0 && errno != EINTR) return io_error("等待声音 IIO buffer");
    if (result > 0 && (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)))
      return Error{"iio_poll_error", "声音 IIO buffer 已移除或报告异常"};
    return std::nullopt;
  }
  // 释放声音流，不释放当前会话仍持有的目录和协作锁。
  void close_stream() noexcept override {
    if (sound_stream_fd_ >= 0) { ::close(sound_stream_fd_); sound_stream_fd_ = -1; }
  }
private:
  // 从声音 sysfs 节点名构造对应 /dev/iio:deviceN。
  static fs::path character_path(const fs::path &sound_device_path) { return fs::path("/dev") / sound_device_path.filename(); }
  // 校验节点名，并将 sysfs dev 中的主次设备号转成 dev_t。
  Result<dev_t> device_number(const fs::path &sound_device_path) {
    const auto name = sound_device_path.filename().string();
    constexpr std::size_t prefix_size = 10; // "iio:device"
    if (name.rfind("iio:device", 0) != 0 || name.size() <= prefix_size ||
        !std::all_of(name.begin() + prefix_size, name.end(), [](unsigned char character) {
          return character >= '0' && character <= '9';
        })) return {std::nullopt, Error{"invalid_iio_device", "声音目录不是标准 IIO 设备节点名"}};
    const auto device_number_text = read_attribute(sound_device_path / "dev");
    if (!device_number_text) return {std::nullopt, device_number_text.error};
    const auto separator = device_number_text.data->find(':');
    if (separator == std::string::npos) return {std::nullopt, Error{"invalid_iio_device", "sysfs dev 格式无效"}};
    const auto first = parse_integer(device_number_text.data->substr(0, separator));
    const auto second = parse_integer(device_number_text.data->substr(separator + 1));
    if (!first || !second || *first.data < 0 || *second.data < 0 ||
        *first.data > std::numeric_limits<unsigned>::max() || *second.data > std::numeric_limits<unsigned>::max())
      return {std::nullopt, Error{"invalid_iio_device", "sysfs dev 主次设备号无效"}};
    return {::makedev(static_cast<unsigned>(*first.data), static_cast<unsigned>(*second.data)), std::nullopt};
  }
  int device_lock_fd_ = -1;  // 物理设备协作锁文件的描述符，析构时释放。
  int sound_stream_fd_ = -1; // 当前声音 IIO 字符设备描述符，-1 表示未打开。
  std::map<fs::path, int> role_directory_fds_; // 原角色目录 → 已固定的目录描述符。
};

// 仅在本采集函数内部传播错误，外层统一捕获并恢复配置。
struct CaptureFailure {
  Error error; // 保留引发收尾的原始业务或系统错误。
};
// 条件不满足时抛内部异常，统一进入采集收尾和恢复流程。
void require_capture_condition(bool condition, const char *code, const char *message) {
  if (!condition) throw CaptureFailure{{code, message}};
}
// 读取必需文本，失败时将原错误交给统一收尾处理。
std::string read_capture_text(SoundDeviceIo &capture_io, const fs::path &path) {
  const auto result = capture_io.read_text(path);
  if (!result) throw CaptureFailure{*result.error};
  return *result.data;
}
// 执行单次属性写，失败时进入统一收尾，不重发触发。
void write_capture_text(SoundDeviceIo &capture_io, const fs::path &path, const std::string &value) {
  if (const auto error = capture_io.write_text(path, value)) throw CaptureFailure{*error};
}
// 读取并严格解析本次声音驱动状态。
SoundStatus read_sound_status(SoundDeviceIo &capture_io, const fs::path &sound_device_path) {
  const auto parsed = parse_sound_status(read_capture_text(capture_io, sound_device_path / "sound_capture_status"));
  if (!parsed) throw CaptureFailure{*parsed.error};
  return *parsed.data;
}

} // namespace

// 完整声音会话；只有数据校验和配置恢复都成功才返回批次。
SoundCaptureOutcome capture_sound(const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id,
    const std::atomic<bool> &stopping, SoundDeviceIo *device_io,
    std::chrono::milliseconds timeout) {
  NativeSoundIo native;
  const auto transaction_started = std::chrono::steady_clock::now();
  auto &capture_io = device_io ? *device_io : static_cast<SoundDeviceIo &>(native);
  SoundCaptureOutcome outcome;
  auto &evidence = outcome.evidence;
  const auto &feature_device_path = mapping.feature_path;
  const auto &sound_device_path = mapping.sound_path;
  std::string identity;
  bool changed_settings = false;
  bool stream_open = false;
  std::thread trigger;
  std::atomic<bool> trigger_done{false};
  std::optional<Error> trigger_error;
  std::shared_ptr<SoundBatch> candidate;
  // 每次关键步骤复核指纹，防止重编号或替换后继续使用旧上下文。
  const auto same_device = [&] {
    const auto current = capture_io.identity(mapping);
    return current && *current.data == identity;
  };
  // 保存采集前设置，后续恢复只使用这份会话快照。
  const auto remember = [&](const std::string &key, const fs::path &path) {
    evidence.saved_settings.emplace(key, read_capture_text(capture_io, path));
  };
  // 修改前确认设备身份，写入仍由已固定的角色目录限定。
  const auto change = [&](const fs::path &path, const std::string &value) {
    require_capture_condition(same_device(), "device_changed", "写配置前 IIO 设备身份已变化");
    write_capture_text(capture_io, path, value);
  };
  // 触发返回后停流、恢复布局/容量/模式，逐项记录恢复错误。
  const auto restore = [&] {
    capture_io.close_stream();
    stream_open = false;
    if (!changed_settings) return;
    if (!same_device()) {
      evidence.restore_errors.push_back({"device_changed", "设备身份变化，未向替换设备写入恢复配置"});
      return;
    }
    // 恢复单个已保存设置，并通过读回确认结果。
    const auto restore_one = [&](const std::string &key, const fs::path &path) {
      if (!same_device()) {
        evidence.restore_errors.push_back({"device_changed", "恢复期间设备身份变化"});
        return;
      }
      const auto original = evidence.saved_settings.find(key);
      if (original == evidence.saved_settings.end()) return;
      if (const auto error = capture_io.write_text(path, original->second)) evidence.restore_errors.push_back(*error);
      else {
        const auto readback = capture_io.read_text(path);
        if (!readback || *readback.data != original->second)
          evidence.restore_errors.push_back({"restore_unconfirmed", "配置恢复读回不一致：" + key});
      }
    };
    // 先停本服务启用的 buffer，再恢复布局/容量/模式；原来启用的外部 buffer 从未接管。
    if (const auto error = capture_io.write_text(sound_device_path / "buffer/enable", "0")) {
      evidence.restore_errors.push_back(*error);
      return; // 未停 buffer 时不能继续改布局。
    }
    const auto disabled = capture_io.read_text(sound_device_path / "buffer/enable");
    if (!disabled || *disabled.data != "0") {
      evidence.restore_errors.push_back({"restore_unconfirmed", "声音 buffer 未确认关闭，未继续改布局"});
      return;
    }
    for (const auto &entry : evidence.saved_settings)
      if (entry.first.rfind("sound/scan_elements/", 0) == 0)
        restore_one(entry.first, sound_device_path / entry.first.substr(6));
    restore_one("sound/buffer/length", sound_device_path / "buffer/length");
    restore_one("sound/buffer/watermark", sound_device_path / "buffer/watermark");
    restore_one("feature/sensor_acquisition_mode", feature_device_path / "sensor_acquisition_mode");
    restore_one("sound/buffer/enable", sound_device_path / "buffer/enable");
  };
  try {
    require_capture_condition(!stopping.load(), "service_stopping", "服务正在停止，未触发声音采集");
    require_capture_condition(mapping.model == "xyzs", "model_not_supported", "此型号不支持声音采集");
    require_capture_condition(!feature_device_path.empty() && !sound_device_path.empty(), "device_missing", "声音或特征 IIO 设备缺失");
    if (const auto error = capture_io.acquire(mapping)) throw CaptureFailure{*error};
    const auto original_identity = capture_io.identity(mapping);
    if (!original_identity) throw CaptureFailure{*original_identity.error};
    identity = *original_identity.data;
    for (const auto *role : {&feature_device_path, &mapping.raw_path, &sound_device_path}) {
      if (role->empty()) continue;
      require_capture_condition(read_capture_text(capture_io, *role / "buffer/enable") == "0", "external_buffer_active",
              "已有 IIO buffer 启用，未接管外部消费者");
    }
    require_capture_condition(read_capture_text(capture_io, feature_device_path / "sensor_online") == "1", "device_offline", "设备未在线，未触发声音采集");
    evidence.before_status = read_sound_status(capture_io, sound_device_path);
    require_capture_condition(!evidence.before_status->active, "device_busy", "驱动已有声音动作");
    remember("feature/sensor_acquisition_mode", feature_device_path / "sensor_acquisition_mode");
    require_capture_condition(evidence.saved_settings.at("feature/sensor_acquisition_mode") == "feature" ||
            evidence.saved_settings.at("feature/sensor_acquisition_mode") == "raw" ||
            evidence.saved_settings.at("feature/sensor_acquisition_mode") == "alternating",
            "invalid_acquisition_mode", "无法保存未知的采集模式");
    remember("sound/buffer/enable", sound_device_path / "buffer/enable");
    remember("sound/buffer/length", sound_device_path / "buffer/length");
    remember("sound/buffer/watermark", sound_device_path / "buffer/watermark");
    const auto channels = capture_io.scan_channels(sound_device_path);
    if (!channels) throw CaptureFailure{*channels.error};
    const std::set<std::string> required{"in_count0_sound", "in_count1_packet_sequence",
                                         "in_count2_sample_index", "in_timestamp"};
    require_capture_condition(std::set<std::string>(channels.data->begin(), channels.data->end()) == required,
            "invalid_sound_layout", "声音扫描通道与当前支持布局不符");
    for (const auto &channel : *channels.data)
      remember("sound/scan_elements/" + channel + "_en", sound_device_path / "scan_elements" / (channel + "_en"));
    require_capture_condition(same_device(), "device_changed", "设置前 IIO 设备身份已变化");
    changed_settings = true;
    change(feature_device_path / "sensor_acquisition_mode", "feature");
    require_capture_condition(read_capture_text(capture_io, feature_device_path / "sensor_acquisition_mode") == "feature",
            "configuration_unconfirmed", "临时特征模式未确认生效");
    for (;;) {
      require_capture_condition(same_device(), "device_changed", "等待采集路线就绪期间设备身份变化");
      require_capture_condition(!stopping.load(), "service_stopping", "等待声音前置条件时服务停止");
      const auto raw_active = mapping.raw_path.empty() ? "0" : read_capture_text(capture_io, mapping.raw_path / "raw_active");
      require_capture_condition(raw_active == "0" || raw_active == "1", "invalid_raw_status", "原始采集活动状态无效");
      if (raw_active == "0" && read_capture_text(capture_io, feature_device_path / "sensor_online") == "1") break;
      require_capture_condition(std::chrono::steady_clock::now() - transaction_started < timeout,
              "device_not_ready", "等待原始路线结束或设备在线超时，未触发声音");
      std::this_thread::sleep_for(std::chrono::milliseconds{25});
    }
    for (const auto &channel : *channels.data)
      change(sound_device_path / "scan_elements" / (channel + "_en"), "1");
    change(sound_device_path / "buffer/length", "8192");
    change(sound_device_path / "buffer/watermark", "1");
    std::vector<ScanFieldSpec> specs;
    for (const auto &channel : *channels.data) {
      require_capture_condition(read_capture_text(capture_io, sound_device_path / "scan_elements" / (channel + "_en")) == "1",
              "configuration_unconfirmed", "声音扫描通道未确认启用");
      const auto index = parse_integer(read_capture_text(capture_io, sound_device_path / "scan_elements" / (channel + "_index")));
      require_capture_condition(index && *index.data >= 0 && *index.data < 128,
              "invalid_scan_layout", "扫描索引无效");
      specs.push_back({channel, static_cast<unsigned>(*index.data),
                       read_capture_text(capture_io, sound_device_path / "scan_elements" / (channel + "_type"))});
    }
    const auto layout_result = make_scan_layout(std::move(specs));
    if (!layout_result) throw CaptureFailure{*layout_result.error};
    const auto layout = *layout_result.data;
    for (const auto &field : layout.fields) {
      const bool is_sound = field.spec.name == "in_count0_sound";
      const bool is_stamp = field.spec.name == "in_timestamp";
      require_capture_condition(field.type.value_bits == (is_sound ? 32u : is_stamp ? 64u : 16u) &&
              field.type.is_signed == (is_sound || is_stamp),
              "invalid_sound_layout", "声音扫描字段符号或有效位宽不符");
    }
    evidence.scan_layout = describe_scan_layout(layout);
    const auto rate = parse_integer(read_capture_text(capture_io, sound_device_path / "sampling_frequency"));
    const auto count = parse_integer(read_capture_text(capture_io, sound_device_path / "sound_batch_samples"));
    require_capture_condition(rate && *rate.data == 16000 && count && *count.data == 4096,
            "unsupported_sound_parameters", "当前仅支持驱动的 16000 Hz / 4096 点声音能力");
    const auto clock = capture_io.read_text(sound_device_path / "current_timestamp_clock");
    if (clock) evidence.source_clock = *clock.data;
    else if (clock.error && clock.error->system_errno == ENOENT) evidence.source_clock = "unknown";
    else throw CaptureFailure{*clock.error};
    require_capture_condition(read_capture_text(capture_io, sound_device_path / "buffer/length") == "8192" && read_capture_text(capture_io, sound_device_path / "buffer/watermark") == "1",
            "configuration_unconfirmed", "声音缓冲容量或水位读回不一致");
    if (const auto error = capture_io.open_stream(sound_device_path)) throw CaptureFailure{*error};
    stream_open = true;
    require_capture_condition(same_device(), "device_changed", "打开 IIO 后设备身份已变化");
    change(sound_device_path / "buffer/enable", "1");
    require_capture_condition(read_capture_text(capture_io, sound_device_path / "buffer/enable") == "1", "configuration_unconfirmed", "声音 buffer 未确认启用");
    // 禁用→启用应建立空会话；若已有数据，不猜测归属，也不拼入新任务。
    const auto previous = capture_io.read_stream(layout.record_size_bytes * 8192);
    if (!previous) throw CaptureFailure{*previous.error};
    require_capture_condition(previous.data->empty(), "stale_iio_data", "声音 buffer 含未知旧数据，未触发新批次");
    require_capture_condition(!stopping.load() && same_device(), "device_changed", "触发前服务停止或设备发生变化");
    evidence.trigger_attempted = true;
    trigger = std::thread([&] {
      try { trigger_error = capture_io.write_text(feature_device_path / "sensor_sound_capture", "1"); }
      catch (const std::exception &error) { trigger_error = Error{"trigger_failed", error.what()}; }
      catch (...) { trigger_error = Error{"trigger_failed", "声音触发出现未知异常"}; }
      trigger_done.store(true, std::memory_order_release);
    });
    ScanStreamDecoder decoder(layout, 4096);
    candidate = std::make_shared<SoundBatch>();
    candidate->id = operation_id + "-sound";
    candidate->operation_id = operation_id;
    candidate->revision = revision;
    candidate->device_generation = generation;
    candidate->source_clock = evidence.source_clock;
    candidate->samples.reserve(4096);
    bool reading_failed = false;
    std::int64_t previous_timestamp = 0;
    const auto fail_once = [&](Error error) { if (!outcome.error) outcome.error = std::move(error); };
    for (;;) {
      if (const auto error = capture_io.wait_stream(std::chrono::milliseconds{25})) {
        fail_once(*error);
        reading_failed = true;
      }
      bool empty = false;
      // 即使 poll 超时也进行非阻塞 read，排尽不足 watermark 的尾部。
      for (unsigned drain = 0; drain < 32; ++drain) {
        auto bytes = capture_io.read_stream(layout.record_size_bytes * 8192);
        if (!bytes) { fail_once(*bytes.error); reading_failed = true; empty = true; break; }
        if (bytes.data->empty()) { empty = true; break; }
        evidence.received_bytes += bytes.data->size();
        if (reading_failed) continue;
        auto records = decoder.feed(bytes.data->data(), bytes.data->size());
        if (!records) { fail_once(*records.error); reading_failed = true; continue; }
        for (const auto &record : *records.data) {
          const auto index = candidate->samples.size();
          const auto timestamp = record.at("in_timestamp");
          const auto sample = record.at("in_count0_sound");
          if (record.at("in_count1_packet_sequence") != static_cast<std::int64_t>(index / 64) ||
              record.at("in_count2_sample_index") != static_cast<std::int64_t>(index % 64) ||
              timestamp <= 0 || timestamp < previous_timestamp ||
              sample < std::numeric_limits<std::int32_t>::min() || sample > std::numeric_limits<std::int32_t>::max()) {
            fail_once({"invalid_sound_samples", "声音序号、样本或源时间戳校验失败"});
            reading_failed = true;
            break;
          }
          if (index == 0) candidate->first_iio_timestamp_ns = timestamp;
          candidate->last_iio_timestamp_ns = timestamp;
          previous_timestamp = timestamp;
          candidate->samples.push_back(static_cast<std::int32_t>(sample));
        }
      }
      if (!same_device()) fail_once({"device_changed", "声音采集期间 IIO 设备身份变化"});
      if (std::chrono::steady_clock::now() - transaction_started > timeout)
        fail_once({"sound_capture_timeout", "声音采集超时；未重发触发，等待在途写返回并收尾"});
      if (stopping.load()) fail_once({"service_stopping", "服务停止中；在途声音动作继续收流并恢复"});
      if (trigger_done.load(std::memory_order_acquire) && (empty || reading_failed)) break;
      if (reading_failed) std::this_thread::sleep_for(std::chrono::milliseconds{25});
    }
    trigger.join();
    evidence.trigger_succeeded = !trigger_error;
    if (trigger_error) fail_once(*trigger_error);
    if (const auto error = decoder.finish()) fail_once(*error);
    evidence.received_samples = evidence.received_bytes / layout.record_size_bytes;
    if (candidate->samples.size() != 4096)
      fail_once({"incomplete_sound_batch", "未收到恰好 4096 条有效声音扫描记录"});
    require_capture_condition(same_device(), "device_changed", "声音校验前 IIO 设备身份已变化");
    std::vector<ScanFieldSpec> final_specs;
    for (const auto &channel : *channels.data) {
      require_capture_condition(read_capture_text(capture_io, sound_device_path / "scan_elements" / (channel + "_en")) == "1",
              "capture_context_changed", "声音采集期间扫描通道发生变化");
      const auto index = parse_integer(read_capture_text(capture_io, sound_device_path / "scan_elements" / (channel + "_index")));
      require_capture_condition(index && *index.data >= 0 && *index.data < 128,
              "capture_context_changed", "声音采集期间扫描索引发生变化");
      final_specs.push_back({channel, static_cast<unsigned>(*index.data),
                            read_capture_text(capture_io, sound_device_path / "scan_elements" / (channel + "_type"))});
    }
    const auto final_layout = make_scan_layout(std::move(final_specs));
    require_capture_condition(final_layout && describe_scan_layout(*final_layout.data) == evidence.scan_layout &&
            read_capture_text(capture_io, sound_device_path / "buffer/enable") == "1" &&
            read_capture_text(capture_io, feature_device_path / "sensor_acquisition_mode") == "feature" &&
            read_capture_text(capture_io, sound_device_path / "sampling_frequency") == "16000" &&
            read_capture_text(capture_io, sound_device_path / "sound_batch_samples") == "4096",
            "capture_context_changed", "声音采集期间布局、模式或参数发生变化");
    const auto final_clock = capture_io.read_text(sound_device_path / "current_timestamp_clock");
    require_capture_condition((final_clock && *final_clock.data == evidence.source_clock) ||
            (!final_clock && final_clock.error && final_clock.error->system_errno == ENOENT &&
             evidence.source_clock == "unknown"),
            "capture_context_changed", "声音采集期间时间戳时钟发生变化");
    evidence.after_status = read_sound_status(capture_io, sound_device_path);
    const auto &after = *evidence.after_status;
    if (after.active || after.packets != 64 || after.sequence_gaps || after.crc_errors ||
        after.ignored_bytes || after.buffer_drops || after.error ||
        after.captures != static_cast<std::uint32_t>(evidence.before_status->captures + std::uint32_t{1}))
      fail_once({"invalid_sound_quality", "声音最终状态或完成计数未通过校验"});
    candidate->quality = after;
    candidate->at = utc_now();
  } catch (const CaptureFailure &failure) {
    if (!outcome.error) outcome.error = failure.error;
  } catch (const std::exception &error) {
    if (!outcome.error) outcome.error = Error{"sound_capture_failed", error.what()};
  } catch (...) {
    if (!outcome.error) outcome.error = Error{"sound_capture_failed", "声音采集出现未知异常"};
  }
  // 不能让触发线程脱离对象生命周期；触发未返回时不先关闭消费者或恢复 buffer。
  if (trigger.joinable()) trigger.join();
  try { restore(); }
  catch (const std::exception &error) { evidence.restore_errors.push_back({"restore_failed", error.what()}); }
  catch (...) { evidence.restore_errors.push_back({"restore_failed", "声音配置恢复出现未知异常"}); }
  if (stream_open) capture_io.close_stream();
  if (!evidence.restore_errors.empty()) {
    outcome.recovery_required = true;
    if (!outcome.error) outcome.error = Error{"recovery_required", "声音数据已检查，但设备配置恢复未确认"};
  }
  if (!outcome.error && candidate) outcome.batch = std::move(candidate);
  return outcome;
}

} // namespace edgesense
