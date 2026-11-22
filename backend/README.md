# C++ 后端

当前后端以驱动 IIO 接口为依据，提供设备发现、特征缓存观察、XYZS 声音定长单批任务和 HTTP 缓存查询。声音任务默认关闭；没有实现振动裸数据消费者、自动声音消费者、特征历史或通用设置写入。

驱动 ABI 以同一工作区的 [mems_driver IIO 实现](../../mems_driver/iio/ssf_mems_iio.c) 和型号描述为准。XYZ 提供 feature/raw，XYZS 提供 feature/raw/sound。后端的配置、缓存、任务和 HTTP 状态属于服务策略。模块边界见[采集架构说明](docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。

## 并列的采集业务与公共层

- `common/` 提供有界文本读取、数值解析、时间格式化和错误结果。
- `sensor/iio/` 提供属性描述、读回、缓存、驱动状态快照、扫描解码和端点资源会话。
- `sensor/feature/`：读取驱动已经缓存的特征单值、单位换算和新鲜度判断，不宣称产生了完整特征 Buffer 帧。
- `sensor/sound/`：声音状态解析、单批准入策略、固定布局、触发与收流、逐点和整批质量校验。它不调用特征观察模块。
- `domain/operation.hpp`：两类操作共用的 OperationReport/OperationContext；记录实际阶段、驱动前后快照、主错误及清理错误。驱动状态读回时刻与硬件采样时刻分开表达。
- `domain/feature.hpp`、`domain/sound.hpp`：各自的数据和质量结果；`domain/observation.hpp` 在设备组合边界并列聚合。
- `sensor/models/`：XYZ/XYZS 的驱动属性和通道描述，明确区分型号支持与实例节点存在性。

`AttributeReader` 借用不可变的属性 Profile，型号表只建立一次；独立 AttributeObservations 是一张动态记录表，统一保存文本、存在性、读取时间和错误，不再复制静态访问方式或维护第二张能力表。读取器不依赖 DeviceObservation，也不解释声音状态。每轮去重、设备会话缓存及 30 秒慢速缓存不会刷新原有读回时间；实时校验显式绕过这些缓存。只写命令仅探测存在性，绝不作为普通属性读值。

驱动负责总线和路线调度。后端声音任务只配置自己的端点：全声音通道、length=8192、watermark=1；结束后确认关闭 Buffer，释放流、目录 fd 和端点协作锁，保留固定布局。配置不保存/回滚，其他路线的 Buffer 不被接管。公共 IioSession 与 IioDeviceIo 同样能管理 feature/raw 端点资源，但资源测试不等于已经实现振动采集。

声音仍要求 16000 Hz、4096 点完整单批、64 包顺序、有效时间戳、无驱动质量错误及确认清理；EINTR/超时不自动重发同步触发。自动声音与手动请求共享流，当前单批任务遇到自动 sound 模式或启用自动声音的 alternating 模式时报告冲突，由设备配置方决定模式和路线开关。

特征观察与声音任务都记录公共操作报告；声音特有的初始完成计数只保留在声音会话内部，最终质量只进入 SoundBatch。SoundCaptureEvidence 以及旧 evidence/兼容占位已经移除。声音任务只刷新公共/声音状态，保留其他路线真实的读回时间；配置版本变化会使旧特征结果失去新鲜资格。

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

配置中 `baudRate/sampleRate` 是本机期望值，不向硬件下发。驱动的波特率、采样率等读回值作为独立属性低频展示，并不自动确认整份配置，接口通过 `desiredConfiguration` 明确区分期望配置与属性读回。配置文件变化后重启服务；修订来自传感器配置的稳定指纹，正常遥测不改变修订。`pollIntervalMs` 是用户态观察间隔，不改变采样率或驱动轮询策略。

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

## HTTP 数据契约

```bash
curl http://127.0.0.1:8080/api/v1/snapshot
curl http://127.0.0.1:8080/api/v1/sensors/sensor-1/telemetry
curl http://127.0.0.1:8080/api/v1/health/live
curl http://127.0.0.1:8080/api/v1/health/ready
```

HTTP 仅查询服务缓存。快照按设备提供真实身份、驱动 acquisition 状态和并列的 feature/sound 结果；详细遥测增加属性原文、读取时间、能力和声音样本。acquisition 直接支持驱动的 raw/feature/sound/alternating 请求模式及 none/feature/raw/sound 实际路线，不按页面旧枚举进行限制。

详细遥测只用 `attributes[key]` 表达属性：静态的 supported/access/readPolicy/required 来自型号表，动态的 present/value/at/error 来自读回缓存。不再输出独立 attributeCapabilities。未支持时 supported=false；已支持但未观察时 present=null；已确认缺失时 present=false；读取失败通过 error 保存原因。只探测命令的 at/value 为 null。

`feature.values` 保存逐通道 raw/scale/offset、IIO 值和换算结果，`feature.report` 是本轮观察的公共记录。逐项读取不保证同轮，故 coherent=false；不生成占位 features/rawBatch 或假历史。

`sound.status` 是驱动状态，`sound.batch` 是验收且清理成功后发布的完整批次；声音队列/等待清理/清理失败仅放在 sound 下。快照中的批次摘要不带样本，详细遥测带样本。声音任务响应以 report 返回公共阶段、beforeState/afterState 和错误，不再提供声音专属 evidence。

完整性是声音批次的发布约束，不存储或输出可变 complete 标记；expectedSamples 从声音固定合约生成。任务参数只保存在 request 中，响应按该请求生成 key/value；configPending 根据请求/生效版本计算，解析时仍校验驱动原字段的一致性。

`health/ready` 按各路线独立判断：特征新鲜且至少有一项有效换算值，或启用的声音任务有效在途/存在新鲜完整批次，可以使该设备就绪。某条路线的失败不会直接抹除另一条路线的数据。共享设备身份或驱动配置失效仍会影响使用同一来源的结果。

跨域来源按 corsOrigins 精确匹配。可选 webRoot 只提供静态文件与 SPA 回退，不能改变后端数据模型；路径穿越与越界符号链接被拒绝。

## 当前边界

振动裸数据、特征历史、设置写入、训练、固件更新等业务尚未实现，相应动作继续明确拒绝。当前 HTTP 类型以此目录中的领域类型和序列化为准，不以旧前端接口作为兼容约束。

新增振动消费者应复用公共端点 I/O、IioSession、扫描布局和操作记录，在独立业务模块实现振动的数据形态、参数和质量策略，再接入设备组合边界；不要复制声音代码或使用声音固定采样参数。该业务本轮没有实现。

主机夹具只能验证用户态行为。本轮没有部署或访问真实采集硬件；板端 ABI、真实吞吐、长期通信稳定性和掉电恢复需另外验收。
