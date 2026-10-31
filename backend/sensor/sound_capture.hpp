#pragma once

#include "domain/types.hpp"
#include <atomic>
#include <memory>

namespace edgesense {

// 唯一设备执行线程使用此接口；触发写线程只调用 write_text。
// 虚拟实现用于夹具测试，生产实现始终要求真正的 IIO 字符设备。
class SoundDeviceIo {
public:
  virtual ~SoundDeviceIo() = default; // 允许通过基类指针安全释放真实或测试实现。
  // 只读取得一个 sysfs 属性的文本，失败保留错误。
  virtual Result<std::string> read_text(const std::filesystem::path &path) = 0;
  // 单次写入属性；触发命令遇到 EINTR 或短写也不得自动重发。
  virtual std::optional<Error> write_text(const std::filesystem::path &path,
                                         const std::string &value) = 0;
  // 返回 sound/scan_elements 中可选字段的名称。
  virtual Result<std::vector<std::string>> scan_channels(const std::filesystem::path &sound) = 0;
  // 核对角色目录和字符设备，并生成用于检测替换的身份指纹。
  virtual Result<std::string> identity(const DeviceMapping &mapping) = 0;
  // 取得物理设备的协作锁，并固定后续写入所属的目录。
  virtual std::optional<Error> acquire(const DeviceMapping &mapping) = 0;
  // 打开与声音 sysfs 节点相匹配的非阻塞 IIO 字符设备。
  virtual std::optional<Error> open_stream(const std::filesystem::path &sound) = 0;
  // 最多读取给定字节数；暂时无数据时成功返回空数组。
  virtual Result<std::vector<std::uint8_t>> read_stream(std::size_t maximum_bytes) = 0;
  // 有限等待可读事件；超时后调用方仍需要尝试排空尾部。
  virtual std::optional<Error> wait_stream(std::chrono::milliseconds timeout) = 0;
  virtual void close_stream() noexcept = 0; // 关闭当前流，允许重复调用且不抛异常。
};

// 一次声音会话的返回值；成功批次与恢复问题分别表达。
struct SoundCaptureOutcome {
  std::shared_ptr<const SoundBatch> batch; // 数据和恢复都成功时才有值。
  std::optional<Error> error;             // 准备、触发、收流或校验的失败原因。
  bool recovery_required = false;        // 配置恢复未确认，后续动作需要阻止。
  SoundCaptureEvidence evidence;         // 本次任务独立保存的设置和状态证据。
};

// 保存设置 → 并行触发/收流 → 校验 → 恢复；可注入 I/O 供主机测试。
// 停止或超时不会重发触发，也不会让仍运行的内核写线程脱离生命周期。
SoundCaptureOutcome capture_sound(const DeviceMapping &mapping, const std::string &revision,
    const std::string &generation, const std::string &operation_id,
    const std::atomic<bool> &stopping, SoundDeviceIo *device_io = nullptr,
    std::chrono::milliseconds timeout = std::chrono::seconds{45});

} // namespace edgesense
