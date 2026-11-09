# C++ 后端

阅读当前整体逻辑、类的分工和后续开发顺序，先看 [后端技术说明](../docs/BACKEND_TECHNICAL_GUIDE.md)；结构体成员和函数用途也在对应头文件中有简短注释。

当前实现设备发现、按物理父设备配对、特征单值观察、属性读取策略与缓存、快照/遥测 HTTP，以及 [后续计划](../docs/BACKEND_NEXT_STAGE_PLAN.md) 的 XYZS 声音单批任务与 buffer 收流。默认监听 `127.0.0.1:8080`，声音动作默认关闭；显式启用后只开放受控声音采集，不抢占串口，不开放普通设置、固件或振动触发。

单位规则为 **raw/offset/scale → IIO 标准单位 → 明确的业务单位**。温度先得到毫摄氏度再转 °C，速度先得到 m/s 再转 mm/s。声音等自定义通道存在手册/驱动冲突，先保留原始证据，不输出假定为已确认的 Pa/dB；详见 [单位约定](docs/UNITS.md)。

通道定义按型号独立放在 [XYZ](sensor/models/xyz.cpp) 和 [XYZS](sensor/models/xyzs.cpp)，由 [channels_for_model](sensor/channels.cpp) 查表取得；共有的单轴特征复用一个辅助函数。型号差异不放在 `observe_sensor()` 的通用读取流程中。新增通道表时在该入口登记；设备发现规则和配置支持范围仍需分别核对，当前仍只支持 XYZ/XYZS。

[领域类型](domain/types.hpp) 区分返回数据 `Result::data`、属性文本 `Attribute::text`、换算值 `Quantity::output_value` 和设备目录 `*_path`。单通道不再重复保存时间，遥测的通道 `at` 统一取本轮 `Observation::feature_at`，不表示逐项 sysfs 读取是同步采样。属性读取时间、UTC 结果时间、样本年龄和单调计时基准继续分别保存，用于证据展示及过期判断；API JSON 字段名保持原有契约。

## 属性读取与声音状态

[AttributeSpec](sensor/attributes.hpp) 与测量通道 Channel 分开：前者声明设备角色、相对路径、访问方式、必需性和读取策略，型号表仍在 `sensor/models/` 下。只读取清单中的路径，不递归遍历所有属性；`sensor_raw_capture`、`sensor_sound_capture`、`sensor_firmware_update` 等只写入口只检查存在性，不打开或读取。

[AttributeReader](sensor/attribute_reader.cpp) 在同一轮内去重；状态与测量值每轮读，静态能力/扫描类型按设备身份缓存，可能访问串口的属性成功读回后每 30 秒刷新。缓存保留实际读取时间，失败下一轮重试。型号、父路径、配置修订或角色目录身份变化、发现/选择失败时使缓存失效。Collector 为每只配置传感器保留独立缓存。

XYZS 读取 `sound/sampling_frequency`、`sound/sound_batch_samples` 和 `sound/sound_capture_status`。声音状态必须包含有效的八个字段，格式错误保留原文和错误，只影响声音状态；XYZ 明确标为不支持声音。支持声音的实例缺少 sound 节点时标为设备缺失。声音计数不转换成 Pa 或 dB。

## 启用声音单批采集

在本机配置顶层增加 `"enableSoundCapture": true` 并重启服务。缺省为 `false`，原只读配置无需修改。启用后前端 HTTP 模式的声音面板显示单次采集入口；型号、设备状态和实际能力仍会单独限制受理。

声音任务建立固定的 sound Buffer 基准配置：全声音扫描通道开启、length=8192、watermark=1；结束时关闭并确认 Buffer，关闭流句柄、释放设备协作锁，保留布局和容量供下次使用。会话不保存或回滚旧设置。模式、路线开关和振动窗口由新版驱动统一调度；后端不切到 feature，不等待 raw 空闲，也不接管特征/振动 Buffer。仅在 4096 点/16000 Hz、逐点序号、时间戳、驱动质量及停流清理均通过后发布 `soundBatch`。每只设备串行、不同设备独立；同一 `clientRequestId` 不重复触发。声音 Buffer 已启用时拒绝接管。

声音动作要求新版 `sensor_acquisition_status`。状态、请求/生效模式和配置版本用于确认本批归属；旧驱动缺少状态时不会回退到临时切模式。当前 API 仍是手动单批：`sound` 自动模式或启用 `sensor_alternating_sound_en=1` 的交替模式返回 `automatic_sound_active`，由设备配置方先停用自动声音。后端不修改这些设置；新驱动默认交替声音已启用，也受此限制。交替配置等待生效时暂缓受理，非自动声音的手动振动窗口可由驱动在批间插入声音。协作锁不能约束不遵守锁约定的外部工具；采集期间外部配置变化会使结果失效，后端不会恢复或覆盖外部模式。

本次只适配已有声音任务；前端及快照仍保留 raw/feature/alternating 契约，尚未接入自动声音页面或后台循环消费者。独立 `sound` 模式在观察中明确标记当前快照不支持，实际模式和调度路线保留在原始属性中。适配范围和主机回归见 [驱动适配记录](tests/sound/DRIVER_COMPATIBILITY_2026-11-06.md)。

`sound_capture.cpp` 负责会话准入、基准配置和质量审计，`sound_stream.cpp` 负责触发线程与收流解码，`sound_device_io.cpp` 封装 Linux I/O；三个小接口分别描述属性、流和设备所有权。停止服务先停止受理新任务，再等在途触发和收流结束并清理资源。用户态超时不等于取消内核同步写；不自动重发触发。Buffer 关闭失败会保留证据并通过 `cleanup_required` 门禁拒绝后续动作。API 仅表达当前采集与清理证据，使用 `cleanupErrors`、`cleanupRequired`；旧字段 `savedSettings`、`restoreErrors`、`recoveryRequired` 已删除。当前架构与回归见 [声音会话重构记录](tests/sound/SOUND_CAPTURE_REFACTOR_2026-11-06.md)。

## 构建与检查

在项目根目录执行，需要 Linux、C++17 编译器、CMake ≥ 3.16；测试需要 Python 3。网络/JSON 头文件与许可证已固定版本放入 `third_party/`，构建不联网。

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 2
ctest --test-dir backend/build --output-on-failure
```

仅部署构建可加 `-DBUILD_TESTING=OFF`，不要求 Python。测试范围和运行方法见 [tests/README.md](tests/README.md)。

## 在板端配置和运行

首先只读发现设备：

```bash
./backend/build/edgesense_server --discover
```

输出每个物理父设备和 feature/raw/sound 的实际路径，不根据同名 `name` 或相邻编号猜测。把对应父设备写进本机配置；优先用输出的完整 canonical 父路径，也接受无歧义的 `serial0-0` 这类 serdev 名称。

复制 [config.example.json](config.example.json) 到忽略的本机目录，修改型号、机壳端口和父设备映射。示例中的第二只传感器不存在时应删除对应配置；稳定 `id` 不随 IIO 编号变化。下面命令中的参数均从项目根目录解释：

```bash
mkdir -p backend/build/local
cp backend/config.example.json backend/build/local/config.json
# 编辑本机配置后，先读一次并退出。
./backend/build/edgesense_server --config backend/build/local/config.json --once
# 前台常驻；Ctrl+C 或 SIGTERM 正常退出。
./backend/build/edgesense_server --config backend/build/local/config.json
```

`--once` 输出 `{snapshot, telemetry}`。所有配置传感器均有新鲜、可换算的温度时返回 0，否则返回 1，同时保留每只设备的错误说明。`--discover` 为空表示当前没有发现支持的实例，不代表通信或硬件验收通过。

配置中 `baudRate/sampleRate` 是本机期望值，不向硬件下发。驱动的波特率、采样率等读回值作为独立属性低频展示，并不自动确认整份配置，因此仍为 `configurationConfirmed:false`。配置文件变化后重启服务；修订来自传感器配置的稳定指纹，正常遥测不改变修订。`pollIntervalMs` 是用户态观察间隔，不改变采样率或驱动轮询策略。

### 配置字段速查

标准 JSON 不支持注释，因此将 [config.example.json](config.example.json) 的字段说明放在这里。未填的可选项使用代码默认值。

| 顶层字段 | 用途与默认值 |
| --- | --- |
| `schemaVersion` | 配置格式版本，必填且为 `1`。 |
| `iioRoot` | IIO 设备目录绝对路径，默认 `/sys/bus/iio/devices`。 |
| `host` / `port` | 监听地址与端口，默认 `127.0.0.1:8080`；端口 `0` 自动分配。 |
| `pollIntervalMs` | 每只设备采集完成后的等待时间，默认 `1000` ms。 |
| `staleAfterMs` | 输入过期阈值，默认 `15000` ms，不能小于观察间隔。 |
| `enableSoundCapture` | 可选布尔值，默认 `false`；只开启 XYZS 声音单批任务。 |
| `corsOrigins` | 允许的浏览器来源列表，默认空；按完整 origin 精确匹配。 |
| `webRoot` | 可选前端构建目录绝对路径，启用时必须有 `index.html`。 |
| `sensors` | 传感器配置数组，必填，支持 1～16 项。 |

| 每项 `sensors` 字段 | 用途与默认值 |
| --- | --- |
| `id` | 必填、唯一的业务标识，只含 ASCII 字母、数字、`-`、`_`。 |
| `name` | 必填，界面显示的测点名称。 |
| `port` | 必填、唯一的机壳端口标签，例如 `RS485-1`；不是 Linux 设备路径。 |
| `model` | 必填，`xyzs` 或 `xyz`。 |
| `parent` | 必填、唯一的物理父设备映射，完整绝对路径或无歧义的 serdev 名称。 |
| `baudRate` | 期望波特率，默认 `128000`，当前不下发硬件。 |
| `sampleRate` | 期望采样率，单位 Hz；XYZS 默认 `5333.4`，XYZ 默认 `1333.35`。 |

## HTTP 与前端联调

```bash
curl http://127.0.0.1:8080/api/v1/snapshot
curl http://127.0.0.1:8080/api/v1/sensors/sensor-1/telemetry
curl http://127.0.0.1:8080/api/v1/health/live
curl http://127.0.0.1:8080/api/v1/health/ready
```

快照和遥测只读取缓存，不发起 IIO 读取。`latestValues` 是逐通道观察结果，包含 raw、scale、offset、IIO 值/单位、业务值/单位和错误；前端在当前值面板展示，不把逐项 sysfs 读取拼成趋势历史。快照 `rms` 明确定义为 X 轴普通加速度 RMS，单位 m/s²。

逐项 sysfs 读取不保证同轮，因此 `coherent:false`、`features:[]`、`rawBatch:null`。新鲜度根据真实 `sensor_sample_age_ms` 和单调经过时间判断，缺失/解析失败/离线/过期输出 null，旧缓存不会靠 HTTP 请求续期。没有模型时报告未知，监测能力不可用。

前端构建/启动时设置 `VITE_DATA_SOURCE=http`、`VITE_API_BASE_URL=http://127.0.0.1:8080`（不要在 base 后再写 `/api/v1`）。开发页 origin 必须列入 `corsOrigins`，例如 `http://localhost:5173` 与 `http://127.0.0.1:5173` 是两个不同 origin。HTTP 失败不会回退 mock。

如同源托管已有前端构建，在本机配置设置 `webRoot` 为 `frontend/dist` 的绝对路径；局域网使用时显式设置 `host` 并按实际网络配置访问地址。静态资源的 SPA 回退不覆盖 `/api`，路径穿越和越界符号链接拒绝访问。

`health/live` 表示进程响应；`health/ready` 按独立路线判断：新鲜可换算特征、服务拥有的有效期内声音动作，或新鲜完整声音批次可以使该传感器就绪；Buffer 清理未确认或离线不能就绪。响应另列正在采集的数量，不能把它当作已有完整数据。一只离线时其他采集线程继续工作，不应以此不断重启整个服务。

## 当前边界与下一步

配置、监测开关、训练、模型、资产修改、远程协助和固件写接口目前统一拒绝，返回 501 和说明，不伪装执行成功。GET 未实现接口返回 JSON 404。快照和遥测均提供服务能力；设备实例能力分别表达型号支持、当前可执行状态与原因。真实服务的前端按钮和调用入口按能力限制操作，演示模式独立保留。

阶段 1 的属性与能力基线见 [阶段 1 记录](../docs/BACKEND_STAGE1_REPORT.md)，声音单批实现见 [声音记录](../docs/BACKEND_SOUND_REPORT.md)。后续按 [分阶段计划](../docs/BACKEND_NEXT_STAGE_PLAN.md)逐步加入特征历史、振动批次和设置写入。没有接入真实训练程序、生产认证、systemd 部署或板端长测。

主机临时 sysfs 测试只能证明用户态行为；真实设备映射、读数、目标板 ABI、通信稳定性和掉电恢复需要板端验证。配置支持替换 `iioRoot` 仅用于明确标记的开发夹具，不能把合成输入当作实测结果。

共享契约见 [API.md](../docs/API.md)，完整目标与阶段见 [开发指导](../docs/BACKEND_DEVELOPMENT_GUIDE.md)。
