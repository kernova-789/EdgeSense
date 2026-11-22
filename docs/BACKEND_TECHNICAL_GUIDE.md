# 后端技术说明与后续开发方向（2026-10-31 阶段记录）

当前模块、源码入口与采集规则见[后端说明](../backend/README.md)和[采集架构](../backend/docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。

源码核对：2026-10-31。本文说明当前 C++17 后端及其与 Vue 页面的连接，类、结构体和成员的简短说明直接写在对应头文件中。接口细节见 [API.md](API.md)，分阶段任务见 [后续计划](BACKEND_NEXT_STAGE_PLAN.md)，声音交付证据见 [声音开发记录](BACKEND_SOUND_REPORT.md)。

## 1. 现在已经实现什么

当前服务能发现 XYZ/XYZS 的 IIO 设备，按物理父路径配对 feature/raw/sound 角色，定期观察状态和特征单值，通过缓存提供 HTTP 数据。显式配置 `enableSoundCapture=true` 后，还能为 XYZS 执行一批声音采集，完成收流、校验和配置恢复，再向页面发布波形。

特征历史、振动 buffer 消费、普通设置写入、训练、固件升级和远程操作仍未接入真实后端。`features` 保持空数组，`rawBatch` 保持 null；最新单值单独放在 `latestValues`，不会通过重复轮询制造趋势历史。

```mermaid
flowchart LR
    sensor[物理传感器] --> driver[mems_driver 内核驱动]
    driver --> sysfs[IIO sysfs 属性]
    driver --> buffer[IIO 声音字符设备]
    sysfs --> observer[observe_sensor + AttributeReader]
    observer --> collector[Collector 最新观察缓存]
    buffer --> capture[capture_sound 声音会话]
    capture --> collector
    collector --> json[API JSON 序列化]
    json --> vue[Vue 页面]
    vue --> queue[SoundOperations 任务队列]
    queue --> capture
```

驱动负责硬件协议，后端通过公开 IIO 接口访问它。HTTP 线程只查询缓存或提交任务；串口访问和同步采集不会放在 HTTP 线程里执行。

## 2. 文件与职责

| 入口 | 主要职责 | 阅读时关注什么 |
| --- | --- | --- |
| [main.cpp](../backend/main.cpp) | 命令行入口、信号处理和生命周期 | 如何创建、启动、停止 Collector |
| [domain/config.cpp](../backend/domain/config.cpp) | 读取 JSON 配置、检查范围、生成修订 | 期望配置与硬件读回的区别 |
| [domain/types.hpp](../backend/domain/types.hpp) | 模块间传递的数据结构 | 属性、测量、声音批次及各种时间 |
| [sensor/sensor.cpp](../backend/sensor/sensor.cpp) | 设备发现、选择、一轮只读观察 | 实际父路径配对、局部错误和换算 |
| [sensor/channels.cpp](../backend/sensor/channels.cpp) | 按型号取得测量通道表 | Channel 只描述名称和单位 |
| [sensor/attributes.cpp](../backend/sensor/attributes.cpp) | 公共属性规则和型号注册表 | 角色、访问方式、必需性、读取频率 |
| [sensor/models](../backend/sensor/models) | XYZ/XYZS 的通道和属性增补 | 型号差异不散落在通用采集流程里 |
| [sensor/attribute_reader.cpp](../backend/sensor/attribute_reader.cpp) | 有限属性读取、去重及跨轮缓存 | 只写命令不作为普通文本读取 |
| [sensor/units.cpp](../backend/sensor/units.cpp) | raw/scale/offset 与单位换算 | 错误和缺值不转换成零 |
| [sensor/iio_scan.cpp](../backend/sensor/iio_scan.cpp) | 扫描类型、对齐、整数解码、短读拼接 | 数据格式取自驱动元数据 |
| [sensor/sound_capture.cpp](../backend/sensor/sound_capture.cpp) | 声音设备所有权、触发、收流、校验和恢复 | 成功发布必须经过完整收尾 |
| [sensor/acquisition_state.cpp](../backend/sensor/acquisition_state.cpp) | 新驱动调度状态解析和手动声音准入 | 能力、入队、执行复用同一规则 |
| [collector/collector.cpp](../backend/collector/collector.cpp) | 连接观察、任务执行和发布缓存 | 每设备 I/O 锁与缓存锁分工 |
| [collector/sound_operations.cpp](../backend/collector/sound_operations.cpp) | 声音任务排队、去重、查询和执行线程 | 请求 ID、任务 ID、终态证据 |
| [api/server.cpp](../backend/api/server.cpp) | 路由、来源检查、请求校验及响应 | 只放开声音任务这一条写入路径 |
| [api/serialization.cpp](../backend/api/serialization.cpp) | C++ 数据转 JSON | 不在序列化时读取设备 |

## 3. 服务如何启动和停止

`main()` 提供三条运行路径：

1. `--discover`：发现并输出角色映射，不启动采集线程。
2. `--config FILE --once`：加载配置，同步观察一轮，输出 `{snapshot, telemetry}` 后退出。
3. `--config FILE`：启动观察线程、可选声音任务线程和 HTTP 服务。

`Collector` 构造函数先保存配置、创建每设备缓存和 I/O 锁，并把初始观察标为 `initializing`。`start()` 才创建线程。`stop()` 先改变运行标志，唤醒等待，再等待在途声音会话恢复配置以及全部线程退出；析构函数也调用 `stop()`。

信号处理函数只修改原子停止标志。正常线程接到停止请求后处理 HTTP 退出、join 和资源释放，不在信号回调中做这些操作。同步内核触发写可能仍在等待硬件，停止标志不能强行取消它。

## 4. 一轮状态观察怎样形成

### 4.1 发现与选择

例如同一只 XYZS 可能注册为：

```text
实际父目录 .../serial0-0/
  iio:device7    name=ssf_mems_xyzs
  iio:device19   name=ssf_mems_xyzs_raw
  iio:device25   name=ssf_mems_xyzs_sound
```

编号可以改变，三个角色也不要求相邻。`discover_devices()` 解析真实路径，按父目录组织 `DeviceMapping`。`select_device()` 再用配置的 `parent`、`model` 选择唯一实例；重复角色、型号冲突或父设备歧义会明确失败。

配置中的 `sensorId` 是业务身份，`iio:deviceN` 是当前注册节点。服务用目录和修订指纹检测替换，另生成 `device_generation` 交给任务和页面核对；两者用途不同。

### 4.2 读取与换算

`observe_sensor()` 的主要步骤是：

1. 发现并选择设备，创建本轮 `Observation`。
2. 读取在线状态、样本年龄和采集模式。
3. `AttributeReader` 根据型号清单补齐状态、能力、扫描元数据及声音状态。
4. 根据 `Channel` 逐个解析 `_raw`、`_scale` 和可选 `_offset`。
5. 确认输入可用并执行单位换算，把各通道结果放入 `measurements`。
6. `Collector` 复核设备指纹，替换发布缓存。

计算顺序是 `(raw + offset) × scale → IIO 单位 → 业务单位`。例如温度先得到毫摄氏度，再转换为摄氏度。只有可选 offset 文件不存在时按 0 处理；权限、格式、溢出等错误不能用 0 代替。

### 4.3 这些结构体分别存什么

| 类型 | 内容与用途 |
| --- | --- |
| `Result<T>`、`Error` | 成功数据或错误；`if (result)` 判断是否存在数据，不判断数值是不是零 |
| `SensorConfig`、`Config` | 单设备期望配置及服务配置，不证明硬件已按此配置运行 |
| `DeviceMapping` | 实际发现的父路径、型号和三个 IIO 角色目录 |
| `Channel` | 测量通道的名称与换算单位，不存本次测量结果 |
| `AttributeSpec` | 一项属性的读取约定，与测量通道分开组织 |
| `Attribute` | 属性原文本、实际读取时间和局部错误 |
| `AttributeCapability` | 型号是否声明、节点是否存在及不可用原因 |
| `Measurement`、`Quantity` | 已解析的 raw/scale/offset、换算值、单位及通道错误 |
| `Observation` | 一只设备的最新观察、测量、声音批次引用及新鲜度基准 |
| `SoundStatus` | 驱动声音状态计数，单靠它不能证明用户态已收到完整批次 |
| `SoundBatch` | 一批通过校验和恢复的 4096 点声音计数 |
| `SoundCaptureEvidence`、`SoundCaptureOutcome` | 单次会话的设置/状态/恢复证据，以及返回的批次或失败 |
| `SoundOperationRequest`、`SoundOperation` | 用户动作参数及后台任务进度，不把声音数组复制进每条任务记录 |
| `OperationReply` | 向 HTTP 层返回任务副本、请求错误及 `http_status` |

例如 `attributes["feature/in_temp_raw"]` 保存文本读取证据，`measurements["temp"]` 保存该通道的解析和换算结果，JSON 的 `latestValues.temp` 则是后者的前端表示。这几层服务于排错、计算和展示，不是重复执行三次读取。

### 4.4 缓存策略

`AttributeReader` 为一轮读取上下文，同一属性一轮只访问一次。`Collector` 为每只设备持有独立 `AttributeCache`，静态能力成功后按设备身份缓存，慢速属性成功后每 30 秒刷新，实时状态和测量每轮读取。读取失败下一轮重试，不永久缓存失败。

缓存复用不会更新原属性的 `read_at`。指纹包含父路径、型号、配置修订、角色路径及目录 inode；指纹改变或发现/选择失败使旧设备缓存失效。

`AttributeSpec.required` 描述对应测量或核心状态的依赖，不表示某个辅助属性缺失就让全部测量失败。声音状态格式错误保留原文本和局部错误，独立温度观察可以继续。

## 5. 一次声音动作怎样完成

```mermaid
sequenceDiagram
    participant UI as Vue 页面
    participant HTTP as HTTP 线程
    participant Queue as SoundOperations
    participant Collector as Collector 执行回调
    participant Capture as capture_sound
    UI->>HTTP: POST 声音请求及修订/代次/请求 ID
    HTTP->>Queue: submit
    Queue-->>HTTP: 已受理的任务快照
    HTTP-->>UI: 202 + 任务 ID
    Queue->>Collector: 校验并执行该设备任务
    Collector->>Capture: 持设备 I/O 锁，开始声音会话
    Capture->>Capture: 取得所有权，保存设置并配置扫描
    par 同步触发写线程
        Capture->>Capture: 单次写 sensor_sound_capture=1
    and 当前会话线程
        Capture->>Capture: poll + 非阻塞 read，持续解码
    end
    Capture->>Capture: 校验点数/序号/状态，再恢复并读回配置
    Capture-->>Collector: 完整批次或错误及证据
    Collector->>Collector: 再确认设备代次，发布不可变批次
    Collector-->>Queue: 执行结果
    UI->>HTTP: GET 任务进度及最新遥测
    HTTP-->>UI: 终态 + 当前可用数据
```

### 5.1 队列与去重

`SoundOperations` 每设备一个执行线程，最多一项执行、一项等待。`DeviceQueue.pending_operation_ids` 只存等待任务 ID；`operations_by_id` 保存任务本体；`operation_ids_by_request_id` 让同一客户端请求找到原任务。

同一请求 ID 和相同参数返回原任务，即使设备随后掉线也不重新触发。相同 ID 配不同参数返回冲突。修订和设备代次在入队及实际执行前分别检查。恢复未确认时，新请求和已等待请求都不能继续触发。

本进程内每设备最多保留 1024 条任务记录，达到预算后返回 429，不淘汰去重记录再执行旧请求。任务记录没有跨重启持久化；服务重启后，旧任务不能被当成可自动续发的新动作。

### 5.2 扫描与 I/O 对象

`SoundDeviceIo` 是可替换的设备接口：生产使用 `NativeSoundIo`，主机测试显式注入虚拟 I/O。真实实现检查 sysfs 和字符设备身份，持有物理设备协作锁，并通过固定的原目录 fd 执行属性写入。已经启用的外部声音 Buffer 不会被服务接管；特征/振动 Buffer 可以继续使用。声音会话仅修改自己的 Buffer，直接向驱动提交一次同步手动请求；等待当前振动批次收尾及批间插入由驱动完成。

`AcquisitionState` 解析 `sensor_acquisition_status`，区分请求模式、生效模式及配置版本。相同规则用于 API 能力、任务准入和执行中的新鲜读回。当前单批 API 拒绝自动声音路线，交替配置等待生效时也暂缓，防止混入自动批次。任务前后主机配置版本变化则不发布数据；原模式从未由会话保存、修改或恢复。详见 [适配记录](../backend/tests/sound/DRIVER_COMPATIBILITY_2026-11-06.md)。

`ScanFieldSpec` 保存驱动名称、索引和类型文本，`ScanType` 表示解析后的位编码，`ScanField.byte_offset` 表示字段在记录里的位置，`ScanLayout.record_size_bytes` 表示整条记录的字节数。`ScanStreamDecoder` 将任意长度的读取块拼成完整记录，残片保留到下一次输入。

当前支持 8/16/32/64 位存储的标量整数，以及大小端、有效位和右移。不支持的重复类型或浮点扫描直接拒绝；无符号 64 位值超过 `INT64_MAX` 也明确拒绝。声音当前全字段布局为 16 字节，但实现从扫描元数据计算布局，不直接把输入转换为固定 C++ 结构体。

### 5.3 成功与失败的边界

声音成功要求：同步触发成功返回、恰好 4096 点且采样率 16000 Hz、包号和包内位置连续、s32 值及正向非递减时间戳有效、最终包数 64、异常计数为零、完成计数正确推进，并且设备身份和配置上下文未变。配置恢复及读回确认完成后才发布新 `SoundBatch`。

超时、EINTR、关闭页面或请求取消都不会自动重发触发。45 秒是会话期限和等待收尾提示，不保证内核同步写能在该时间内被中断。损坏批次不补零、不截断凑满；上一有效批次可以保留，但继续显示自己的原完成时间。

## 6. 线程、锁和资源归谁管理

| 对象或成员 | 所有权与保护范围 |
| --- | --- |
| `Collector::workers_` | 每设备观察线程，负责周期性只读观察 |
| `SoundOperations::workers_` | 每设备任务线程，串行执行该设备声音任务 |
| 采集函数的触发线程 | 只做同步触发写，声音会话负责 join，不能分离 |
| `Collector::mutex_` | 保护运行标志和发布观察缓存，持锁时间短 |
| `Collector::device_io_mutexes_` | 串行同一设备的观察和声音动作，避免慢速读回与设置穿插 |
| `SoundOperations::mutex_` | 保护任务队列、记录和序号；执行回调时释放 |
| `NativeSoundIo` | 析构时释放流、角色目录 fd 和协作锁 |
| `shared_ptr<const SoundBatch>` | 多个观察副本共享已发布声音，样本不能通过该引用修改 |

HTTP 复制观察后在锁外序列化。复制 `Observation` 时，map 会复制自己的记录，声音样本数组通过不可变共享指针复用。不同设备可以独立执行，队列锁不会包住阻塞设备动作。

`Collector::running_` 是观察线程是否继续运行，`SoundOperations::stop_requested_` 是声音任务的停止请求，`Observation::online` 是驱动链路状态；这三个布尔量不能互相替代。

## 7. 时间和身份怎样区分

| 数据 | 用途 |
| --- | --- |
| `Attribute::read_at` | 某个属性实际读取尝试的 UTC 时间，缓存复用时不更新 |
| `Observation::received_at` | 后端形成本轮观察的 UTC 时间 |
| `Observation::feature_at` | 通过系统时间减样本年龄估算的特征时间，不是硬件逐点时间 |
| `Observation::age_observed_at` | 单调时钟起点，用来增加缓存中特征的年龄 |
| `Observation::sound_batch_observed_at` | 声音批次独立的新鲜度起点，不依赖特征年龄 |
| `SoundOperation::execution_started_at` | 单调执行计时；与 UTC 的提交/结束时间分开 |
| `SoundBatch::at` | 该批声音被服务确认完成的 UTC 时间 |
| `first/last_iio_timestamp_ns` | IIO 主机时间戳，时钟取自驱动，JSON 使用十进制字符串 |

`system_clock` 用于可读日期时间，`steady_clock` 用于间隔和超时。`utc_now()` 格式化当前系统时间；`iso_time()` 格式化指定系统时间。声音图横轴使用 `i / sample_rate`，不能把 IIO 发布时刻当成传感器逐点 UTC 采样时刻。

业务身份也分层：`sensor_id` 标识配置传感器，`revision` 标识配置内容，`device_fingerprint` 检测实际节点变化，`device_generation` 供跨请求绑定实例，`client_request_id` 去重用户动作，`operation_id` 标识后台任务，`batch_id` 标识产物。

## 8. API 与前端怎样配合

页面读取 `/snapshot` 得到设备摘要和能力，读取 `/sensors/:id/telemetry` 得到属性、最新值和最近声音批次。快照不携带 4096 点数组。HTTP 请求不会创建 JSON 文件作为实时数据中转。

声音 POST 只接受固定的五字段请求，`key=feature/sensor_sound_capture`、`value=1`，包含当前修订、设备代次和客户端请求 ID。声音采集不提升配置修订；其他写入仍返回未实现。HTTP 状态码说明请求是否受理，任务 `state` 说明后台是否执行完成。

前端 `useTelemetry()` 轮询遥测和任务，`validSoundBatch()` 检查完整批次，`reuseTelemetrySignals()` 仅复用相同且归属兼容的数据。`SoundCapturePanel` 显示未标定 count 波形和幅值谱，并导出全部样本。断开、切换、修订或代次变化会清除不兼容冻结数据；结果未确认时保留原请求 ID，显式查询也不创建新的用户动作。

`serviceCapabilities` 表示服务是否实现并启用，`deviceCapabilities` 表示该实例当前是否允许执行，`attributeCapabilities` 表示驱动属性的支持和存在状态。驱动属性可写不等于后端已开放写入。

## 9. 本次注释与命名整理

本次覆盖后端自有业务源码的类、结构体、成员和函数；测试只同步 C++ 标识符引用。注释说明用途、单位、所有权、锁要求和失败边界。保留现有接口行为，不改 JSON 字段、sysfs 名称和采集流程。

| 原命名 | 当前命名 | 原因 |
| --- | --- | --- |
| 请求/任务的 `key`、`value` | `attribute_key`、`requested_value` | 明确是属性目标和请求写入文本 |
| `OperationReply::status` | `http_status` | 区分 HTTP 响应码与任务状态 |
| `devices_` | `device_queues_` | 这里保存队列状态，不是设备对象 |
| `pending` | `pending_operation_ids` | 容器里只有等待任务 ID |
| `operations`、`request_ids` | `operations_by_id`、`operation_ids_by_request_id` | 明确 map 的键和值 |
| 队列 `active`、`started_at` | `has_running_operation`、`execution_started_at` | 明确当前任务执行状态与单调计时起点 |
| `stopping_` | `stop_requested_` | 表示停止请求，不表示线程已经退出 |
| `duplicate()`、`work()` | `find_existing_request()`、`run_device_queue()` | 名称直接说明查找与执行职责 |
| `bits`、`shift` | `value_bits`、`right_shift` | 区分有效位与存储位，说明移位方向 |
| `offset`、`record_bytes` | `byte_offset`、`record_size_bytes` | 把字节单位写进名称，避免与物理量 offset 混淆 |
| 解码器 `records_`、`pending_` | `decoded_record_count_`、`pending_bytes_` | 区分已解码数量和待拼接字节 |
| 扫描描述 `type` | `type_text` | 区分原始编码文本与解析后的 ScanType |
| 缓存 `device_identity` | `device_fingerprint` | 与任务绑定的业务设备代次分开 |
| 描述符 `lock_fd_`、`stream_fd_`、`role_fds_` | `device_lock_fd_`、`sound_stream_fd_`、`role_directory_fds_` | 说明每个 fd 的资源对象 |

例如 C++ 的 `operation.attribute_key` 仍序列化为 JSON 的 `key`，前端不需要同步改接口字段。短作用域中的循环下标或临时值可以使用简短名称；跨模块数据、带单位的数据和长生命周期状态则优先明确含义。

## 10. 下一步开发方向

| 顺序 | 下一步目标 | 可验证的完成条件 |
| --- | --- | --- |
| 先补当前交付证据 | RK3588 上单只声音 1 批、多批，再验证两只设备独立采集 | 原扫描、4096 点、包号、质量、时间戳及配置恢复都能对照；移除/重连不串用旧任务 |
| 阶段 5 | 消费 feature buffer，形成同轮特征帧和最多 120 帧短历史 | 一条扫描记录才形成一帧；轮询旧缓存不产生新历史，采集空档不补假点 |
| 阶段 6 | 振动单批，先 1024 点，再按驱动能力支持其他长度 | 三轴数据、实际 scale/采样率、包序与点数一致，损坏批次不发布 |
| 阶段 7 | 设置白名单、串行执行、写后读回与修订变更 | 旧修订/代次和不支持属性被拒绝，设置确认后才更新修订和相关缓存 |
| 阶段 8 | 资源预算、证据保留、任务恢复和混合负载验收 | 队列/缓存大小有界；重启不盲目重发触发，长期运行与恢复结果有实测记录 |

下一项最小任务应先完成现有声音实现的板端验收记录。源码通过主机夹具和浏览器验证，不能据此认定真实驱动版本、字符设备行为或 RS485 通信稳定性已经验收；后续功能继续按 [分阶段计划](BACKEND_NEXT_STAGE_PLAN.md) 推进。

## 11. 如何验证本次整理

在项目根目录使用独立构建目录，完整编译结束后再执行测试：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
git diff --check
```

本次没有增加功能或新测试；使用现有的单位/属性、扫描/声音、队列及 HTTP 用例检查重命名是否遗漏调用或改变契约。

2026-10-31 实际验证结果：

| 检查 | 结果 |
| --- | --- |
| 独立 Debug 构建 | `/tmp/edgesense-comments-build` 完整构建通过 |
| 后端回归 | CTest 6/6 通过，包含默认只读及声音任务 HTTP 契约 |
| 对外文字核对 | 35 份后端业务/测试源码的字符串及字符字面量与本轮修改前一致 |
| 文档和差异 | 新文档与 README 的 37 个本地链接有效，`git diff --check` 通过 |

以上是主机源码整理验证，未增加新的板端采集或通信稳定性结论。
