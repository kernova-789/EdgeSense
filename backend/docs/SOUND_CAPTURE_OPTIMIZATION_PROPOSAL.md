# EdgeSense 后端声音采集模块架构优化与优雅重构方案

当前架构和契约以 [2026-11-09 采集架构记录](ACQUISITION_ARCHITECTURE_2026-11-09.md) 为准；本文保留原阶段方案或验收记录。

> **文档状态**：方案提议（Draft Proposal）  
> **制定日期**：2026-11-06  
> **目标范围**：`backend/sensor/sound_capture.cpp`、`backend/collector/`、`SoundDeviceIo` 接口体系

---

## 1. 背景与现状评估

在 2026-11-06 的驱动升级中，内核驱动层实现了采集模式（Mode）、路线（Route）及多任务仲裁的自主调度管理。后端已成功移除了“临时切换模式到 feature”以及“等待振动流 raw_active 结束”的逻辑，并通过了 6 项 CTest 单元/集成测试。

然而，对当前后端代码的系统审查表明，代码中仍存在大量**旧驱动时期的防御性残留**与**结构组织瓶颈**：
1. **历史残留的状态借用逻辑**：代码依然保留了针对 sound buffer 自身的 `remember` 和 `restore_one`，每次采集前后执行多达 21 次 sysfs 读写与回读确认。
2. **长达 300 行的“上帝函数”**：`capture_sound` 集硬件锁、状态机协商、sysfs 配置、线程控制、流式拉取、数据解码、质量审计及异常恢复于一身，包含 6 个深度耦合的闭包 lambda。
3. **C 风格的手动收尾（Manual Teardown）**：在最外层通过 catch 块结合手动 `restore()`、`trigger.join()` 与 `close_stream()`，异常安全性高度依赖程序员心智负担。
4. **粗粒度接口**：`SoundDeviceIo` 承担了全部硬件交互责任，违反接口隔离原则（ISP），加大了单元测试桩（Mock）的维护难度。

---

## 2. 核心状态理念重构：从“快照回滚”到“基准清理”

### 2.1 为什么必须淘汰 `remember` 与 `restore_one`？

当前代码在采集前记录旧状态（`remember`），并在退出时恢复（`restore_one`）：
```cpp
// 采集前记录
remember("sound/buffer/enable", sound_device_path / "buffer/enable");
remember("sound/buffer/length", sound_device_path / "buffer/length");
remember("sound/buffer/watermark", sound_device_path / "buffer/watermark");
for (const auto &channel : *channels.data)
  remember("sound/scan_elements/" + channel + "_en", ...);

// 采集后恢复
for (const auto &entry : evidence.saved_settings)
  if (entry.first.rfind("sound/scan_elements/", 0) == 0)
    restore_one(entry.first, sound_device_path / entry.first.substr(6));
restore_one("sound/buffer/length", sound_device_path / "buffer/length");
restore_one("sound/buffer/watermark", sound_device_path / "buffer/watermark");
restore_one("sound/buffer/enable", sound_device_path / "buffer/enable");
```

#### 存在的根本矛盾：
1. **语义悖论**：
   * 前置条件已强制断言：`read(sound/buffer/enable) == "0"`。若外部正在使用，直接拒绝并返回 `external_buffer_active`。
   * 这证明**在采集前 sound buffer 处于闲置状态**。
   * 声音裸数据的采集完全归 `sound_capture` 拥有（Exclusive Ownership）。采集完成后，把 `scan_elements/*_en` 和 `buffer/length` 费尽周折地还原为采集前的值，系统内没有任何其他组件在消费这些状态。
2. **Sysfs I/O 放大损耗**：
   * 采集前：读取 7 个 sysfs 节点。
   * 采集后：先写 7 个节点，再逐一回读验证（Write + Readback Verify），多出 14 次系统调用。
   * 在嵌入式 ARM（如 RK3588）上，这将导致无谓的几十毫秒 I/O 阻塞，拖慢采集会话响应。
3. **实现脆弱性**：
   * `entry.first.substr(6)` 依赖魔数 `6` 剥离 `"sound/"` 前缀，可维护性差。

### 2.2 新设计：显式基准清理模型（Explicit Baseline Cleanup）

```mermaid
flowchart LR
    A["配置期望基准态<br>(8192, watermark=1, channels=1)"] --> B["使能 Buffer & 打开流"]
    B --> C["并行触发与拉流"]
    C --> D["RAII 退出保证：<br>必定写入 buffer/enable=0<br>并关闭流句柄"]
```

* **准入前**：确保 `buffer/enable == 0`；
* **会话中**：按本次任务硬性要求直接配置（无需关心前值是什么）；
* **退出时**：**唯一且必须的清理保证是 `write("buffer/enable", "0")` 并释放字符设备 fd**。
* **收益**：直接删除 40+ 行冗余代码，消除 21 次无谓 sysfs 访问，降低 ARM 板端开销。

---

## 3. 系统组织架构与代码优化五大支柱

### 支柱一：`capture_sound` 流程阶段化拆分（Pipeline Architecture）

将单一巨型函数重构为职责清晰的流水线阶段或会话状态机：

```mermaid
flowchart TD
    S1["1. DeviceSessionGuard<br>(协作锁与设备身份核验)"] --> S2["2. ScheduleHandshake<br>(驱动调度状态与版本核对)"]
    S2 --> S3["3. StreamConfigurator<br>(通道扫描布局与 Buffer 参数配置)"]
    S3 --> S4["4. StreamConsumer<br>(非阻塞收流 + 触发线程安全同步)"]
    S4 --> S5["5. QualityAuditor<br>(包连续性、时间戳与硬件质量审计)"]
    
    style S1 fill:#f9f,stroke:#333,stroke-width:1px
    style S4 fill:#bbf,stroke:#333,stroke-width:1px
    style S5 fill:#dfd,stroke:#333,stroke-width:1px
```

* **`DeviceSessionGuard`**：封装 `acquire` 与关键步骤身份指纹复核。
* **`ScheduleHandshake`**：抽离 `read_schedule()` 与 `confirm_schedule()`，作为纯净的状态检查阶段。
* **`StreamConfigurator`**：负责 scan_elements 与 buffer 的配置及校验。
* **`StreamConsumer`**：仅专注于 poll/read 循环与 `ScanStreamDecoder` 解码，负责触发写线程与流结束的竞态处理。
* **`QualityAuditor`**：执行 4096 点样本完整性与驱动 `SoundStatus` 计数审计。

### 支柱二：现代化 RAII 资源生命周期管理（Zero Manual Cleanup）

彻底废除在 `catch` 后手动手写 `restore()`、`close_stream()` 和 `trigger.join()` 的模式，改用严谨的 RAII 守卫：

```cpp
// 1. Buffer 运行期守卫：析构时确保安全关闭，杜绝内核 kfifo 泄露
class ScopedBufferEnable {
public:
  ScopedBufferEnable(SoundDeviceIo &io, const fs::path &sound_path)
      : io_(io), sound_path_(sound_path) {
    if (auto err = io_.write_text(sound_path_ / "buffer/enable", "1"))
      throw CaptureFailure{*err};
  }
  ~ScopedBufferEnable() noexcept {
    // 强保证：无论任何异常退出，退出作用域必定关闭 buffer
    io_.write_text(sound_path_ / "buffer/enable", "0");
  }
private:
  SoundDeviceIo &io_;
  fs::path sound_path_;
};

// 2. 线程同步守卫：确保写触发线程生命周期绝不脱离
class ScopedThreadJoin {
public:
  explicit ScopedThreadJoin(std::thread &t) : thread_(t) {}
  ~ScopedThreadJoin() {
    if (thread_.joinable()) thread_.join();
  }
private:
  std::thread &thread_;
};
```

### 支柱三：统一错误处理模型（消除内部异常割裂）

* **现状**：外部采用 `Result<T>` 单子，内部私有 `CaptureFailure` 异常抛出，收流循环中又用 `fail_once` 闭包手动记错。
* **方案**：
  * 在收流解码这一核心密集循环中，将状态机结果与错误收敛在结构化的 `CaptureContext` 中；
  * 如果在阶段间传递数据，采用函数式管道早退机制（Early-exit），消除在局部业务流中频繁 throw/catch 的开销，使异常只用于真正未预期的系统级灾难。

### 支柱四：接口隔离（ISP）与测试解耦

现有的 `SoundDeviceIo` 承载了太多异构功能：
```cpp
// 现有设计：臃肿的全能接口
class SoundDeviceIo { ... }; // 兼顾 sysfs 读写、锁管理、流读写、目录迭代
```

#### 优雅拆分方案：
```cpp
// 1. 纯属性读写接口
class ISysfsIo {
public:
  virtual ~ISysfsIo() = default;
  virtual Result<std::string> read_text(const fs::path &path) = 0;
  virtual std::optional<Error> write_text(const fs::path &path, const std::string &value) = 0;
};

// 2. 字符设备流式 I/O 接口
class IIioStream {
public:
  virtual ~IIioStream() = default;
  virtual std::optional<Error> open(const fs::path &sound_path) = 0;
  virtual Result<std::vector<std::uint8_t>> read(std::size_t max_bytes) = 0;
  virtual std::optional<Error> poll(std::chrono::milliseconds timeout) = 0;
  virtual void close() noexcept = 0;
};

// 3. 硬件身份与协作锁接口
class IDeviceAuthenticator {
public:
  virtual ~IDeviceAuthenticator() = default;
  virtual Result<std::string> identity(const DeviceMapping &mapping) = 0;
  virtual std::optional<Error> acquire(const DeviceMapping &mapping) = 0;
};
```
* **测试收益**：测试只拉取流时，只需 Mock `IIioStream`，不需要实现几十行无关的属性读写桩。

### 支柱五：配置常量收敛与防御性消除魔法值

在 `sensor/` 下建立统一的合约常量规范：
```cpp
struct SoundHardwareContract {
  static constexpr std::uint32_t expected_frequency = 16000;
  static constexpr std::size_t expected_batch_samples = 4096;
  static constexpr std::size_t buffer_length = 8192;
  static constexpr std::size_t buffer_watermark = 1;
  static constexpr std::size_t expected_packets = 64;
  
  static const inline std::set<std::string> required_channels{
    "in_count0_sound", "in_count1_packet_sequence",
    "in_count2_sample_index", "in_timestamp"
  };
};
```
彻底根治各文件中散落的 `"8192"`, `"16000"`, `"4096"` 和 `substr(6)` 等脆弱硬编码。

---

## 4. 重构前后代码风貌对比

```carousel
### 重构前：面向过程的长过程与手动收尾
```cpp
SoundCaptureOutcome capture_sound(...) {
  NativeSoundIo native;
  ...
  // 6个嵌套 lambda 共享外部可变引用
  const auto same_device = [&] { ... };
  const auto remember = [&](const std::string &k, const fs::path &p) { ... };
  const auto change = [&](const fs::path &p, const std::string &v) { ... };
  const auto restore = [&] { ... }; // 负责恢复 7 个文件
  
  try {
    // 300 行平铺业务逻辑...
    trigger = std::thread([&] { ... });
    for (;;) { ... }
  } catch (const CaptureFailure &failure) {
    outcome.error = failure.error;
  }
  
  if (trigger.joinable()) trigger.join(); // 手动 join
  try { restore(); } catch (...) { ... } // 手动清理
  if (stream_open) capture_io.close_stream(); // 手动关流
  return outcome;
}
```
<!-- slide -->
### 重构后：清晰的高内聚阶段与 RAII 自动生命周期
```cpp
SoundCaptureOutcome capture_sound(...) {
  NativeSoundIo io;
  SoundCaptureOutcome outcome;
  
  // 1. 会话与安全锁守卫（RAII）
  DeviceSessionGuard session(io, mapping);
  if (auto err = session.acquire_and_verify()) return fail(err);
  
  // 2. 调度状态握手
  if (auto err = verify_schedule_state(io, mapping)) return fail(err);
  
  // 3. 通道与 Buffer 自动守卫（退出作用域自动关闭 buffer）
  auto buffer_guard = ScopedBufferEnable::create(io, mapping.sound_path, SoundContract::default_layout);
  if (!buffer_guard) return fail(buffer_guard.error());

  // 4. 并行消费与触发（ScopedThreadJoin 保证异常时子线程必定回收）
  auto ingest_result = run_stream_pipeline(io, mapping, stopping, timeout);
  if (!ingest_result) return fail(ingest_result.error());

  // 5. 样本与驱动质量核验
  return audit_capture_quality(io, mapping, std::move(*ingest_result.data));
}
```
```

---

## 5. 平滑演进路线图（Three-Phase Migration Plan）

为保证生产环境与现有测试套件绝对安全，建议分三个阶段平稳迁移：

| 阶段 | 核心任务 | 涉及模块 | 验收标准 |
| :--- | :--- | :--- | :--- |
| **Phase 1: 去除状态保存残留** | 1. 废除 `remember` 和 `restore_one`。<br>2. 清理逻辑简化为：退出时确保 `buffer/enable = 0`。<br>3. 废除 `saved_settings` 的实际回写，保持只读证据或置空。<br>4. 消除 `substr(6)` 字符串切片。 | `sound_capture.cpp`<br>`types.hpp` | CTest 6 项全过，删除 21 次无谓 sysfs 读写，性能测试耗时下降。 |
| **Phase 2: 引入 RAII 与常量规范** | 1. 引入 `ScopedBufferEnable` 与 `ScopedThreadJoin` 守卫。<br>2. 提炼 `SoundHardwareContract` 常量规范。<br>3. 消除裸 `thread.join()` 与局部手动 catch-restore。 | `sound_capture.cpp`<br>`domain/types.hpp` | ASan/UBSan 压力测试下零泄漏、异常分支 100% 自动安全收敛。 |
| **Phase 3: 阶段化拆解与接口隔离** | 1. 将 `capture_sound` 拆分为独立阶段函数。<br>2. 拆解 `SoundDeviceIo` 为小型 ISP 接口。<br>3. 简化测试套件中的 Mock 夹具。 | `sound_capture.hpp/.cpp`<br>`tests/sound/capture.cpp` | 业务逻辑复杂度（圈复杂度）显著下降，代码可读性达标。 |

---

## 6. 决策建议与开放性讨论

1. **API 响应契约中的 `savedSettings` 字段**：
   * 目前 `GET /api/sensors/{id}/sound-operations/{opId}` 的 `evidence` 中包含 `savedSettings` 对象。
   * **建议**：为保持前端向后兼容，Phase 1 中该字段可保留为一个固定空对象 `{}` 或记录配置基准参数快照，无需修改前端 TypeScript 类型定义。
2. **重构启动时机**：
   * 目前代码已全部适配新驱动，功能验证完整通过。
   * 建议先采纳 **Phase 1**，以极小的改动面快速消除无谓的 I/O 放大；后续在下一阶段开发时合并推进 **Phase 2 & 3**。

