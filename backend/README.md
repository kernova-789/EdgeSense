# C++ 后端

当前后端以驱动 IIO 接口为依据，提供设备发现、特征缓存观察、XYZ/XYZS 三轴振动单批和 XYZS 声音单批。两条写入路线均须在配置中单独启用。

驱动 ABI 以同一工作区的 [mems_driver IIO 实现](../../mems_driver/iio/ssf_mems_iio.c) 和型号描述为准。XYZ 提供 feature/raw，XYZS 提供 feature/raw/sound。后端的配置、缓存、任务和 HTTP 状态属于服务策略。模块边界见[采集架构说明](docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。

## 模块与执行路径

| 模块 | 职责 |
| --- | --- |
| `common/`、`domain/` | 文本与时间工具、服务配置数据、设备状态和操作报告 |
| `sensor/sensor.hpp`、`sensor/catalog.hpp` | 设备发现、观察、波形采集入口与静态型号描述 |
| `sensor/device_io.cpp`、`sensor/iio.cpp` | Sysfs 访问与端点身份、文件描述符和协作锁、属性读回策略与状态解析 |
| `sensor/iio_session.cpp`、`sensor/scan.cpp` | Buffer 生命周期、扫描配置、收流与二进制解码 |
| `sensor/feature.cpp` | 特征观察和量纲换算 |
| `sensor/waveform.cpp`、`sensor/waveform_parameters.cpp` | 共用的波形采集流程与驱动校验，以及振动和声音各自的参数规则 |
| `collector/` | 每设备拥有周期观察和串行任务执行，发布快照并计算受理能力与服务就绪 |
| `api/` | JSON 配置文件、HTTP 请求与序列化 |

只读观察和采集会话使用各自的 I/O 接口，原生实现复用 sysfs 文本读取与端点身份检查。属性缓存保留真实读回时间，只写属性仅探测存在性。采集会话相对固定的端点目录打开属性进行读写，按请求启用扫描字段并关闭其余字段。会话在触发前后复核扫描布局和 Buffer 状态，退出时确认停流并释放资源。

周期观察访问驱动的内核状态和特征缓存，可与波形任务并行。设备上线后立即安排控制属性读回，之后由任务线程在设备在线且空闲时约每 30 秒再读。首次读回前对应值为空。同一设备的控制属性整轮读回失败时，保留此前的读数和读回时间，详细遥测通过 `controlAttributeError` 显示本轮错误。设备身份变化后，旧设备的属性和波形批次都失效。

同一设备的振动和声音任务串行执行，各自记录 Buffer 清理状态。单次触发使用一条同步 sysfs 写，读线程在写调用返回前持续消费 IIO。两条路线共用批次 ID、来源、包序、IIO 时间戳和驱动完成状态的验收。正在自动采集的同路线不可受理手动任务，驱动 `off` 模式允许手动单批。

| 路线 | 触发值 | 数据 |
| --- | --- | --- |
| 振动 | `default` 或驱动允许的点数 | XYZ 支持 1024 点，XYZS 支持 1024 到 32768 六档。采集前后核对驱动采样率与三轴 scale。超时包含采样时间和按驱动最低波特率估算的传输时间。 |
| 声音 | `1` | XYZS 的 16000 Hz、4096 点原始 PCM。 |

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

`--once` 输出 `{snapshot, telemetry}`。所有配置传感器均在线、设备身份已核验且没有设备级观察错误时返回 0，否则返回 1。特征新鲜度和波形状态分别随结果输出。`--discover` 的空列表表示当前没有发现支持的实例。

波特率和采样率由驱动管理，后端在 `attributes` 中展示实际读回和读回时间。采样参数的调整使用驱动接口。配置文件变化后重启服务。修订来自传感器配置的稳定指纹，`pollIntervalMs` 设置用户态观察间隔。

启用手动波形采集时，运行账户需要相应 IIO 节点的访问权限，并能在 `/run/lock` 创建和打开本账户持有的协作锁。

### 配置字段速查

标准 JSON 不支持注释，因此将 [config.example.json](config.example.json) 的字段说明放在这里。未填的可选项使用代码默认值。

| 顶层字段 | 用途与默认值 |
| --- | --- |
| `schemaVersion` | 配置格式版本，必填且为 `1`。 |
| `iioRoot` | IIO 设备目录绝对路径，默认 `/sys/bus/iio/devices`。 |
| `host` / `port` | 监听地址与端口，默认 `127.0.0.1:8080`；端口 `0` 自动分配。 |
| `pollIntervalMs` | 每只设备采集完成后的等待时间，默认 `1000` ms。 |
| `staleAfterMs` | 输入过期阈值，默认 `15000` ms，不能小于观察间隔。 |
| `enableRawCapture` | 可选布尔值，默认 `false`，开启 XYZ/XYZS 振动单批。 |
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

## HTTP 数据契约

```bash
curl http://127.0.0.1:8080/api/v1/snapshot
curl http://127.0.0.1:8080/api/v1/sensors/sensor-1/telemetry
curl http://127.0.0.1:8080/api/v1/health/live
curl http://127.0.0.1:8080/api/v1/health/ready
```

HTTP 仅查询服务缓存。快照按设备提供真实身份、驱动 acquisition 状态和并列的 feature/raw/sound 结果。详细遥测增加属性原文、读取时间、能力和波形样本。acquisition 支持驱动的 `raw`、`feature`、`sound`、`alternating`、`off` 五种配置模式。实际路线的取值为 `none`、`feature`、`raw`、`sound`。首次应用配置前，`appliedMode` 为 `none`。

详细遥测只用 `attributes[key]` 表达属性：静态的 supported/access/readPolicy/required 来自型号表，动态的 present/value/at/error 来自读回缓存。不再输出独立 attributeCapabilities。未支持时 supported=false；已支持但未观察时 present=null；已确认缺失时 present=false；读取失败通过 error 保存原因。只探测命令的 at/value 为 null。`sensor_feature_capture` 作为驱动属性展示。波形写入使用下方的任务入口。

`feature.values` 保存逐通道 raw/scale/offset、IIO 值和换算结果，`feature.report` 是本轮观察的公共记录。逐项读取不保证同轮，故 coherent=false；不生成占位 features/rawBatch 或假历史。

用 `POST /api/v1/sensors/<id>/iio/operations` 提交任务。请求包含 `key`、`value`、`expectedRevision`、`expectedDeviceGeneration` 和 `clientRequestId`，均为字符串。前两个字段使用下表，修订和代次取自遥测，重试同一动作时复用相同请求 ID。

| key | value |
| --- | --- |
| `feature/sensor_raw_capture` | `default` 或十进制点数，执行前与驱动支持列表核对。 |
| `feature/sensor_sound_capture` | `1`。 |

使用返回的任务 ID 查询 `GET /api/v1/sensors/<id>/iio/operations/<operation-id>`。任务报告包含路线、阶段、前后驱动状态和错误。成功批次发布到对应路线的 `batch`，快照提供摘要，遥测提供样本。

`raw.batch.samples` 是按 X、Y、Z 排列的有符号三轴计数，乘同轴 `scales` 得到 m/s²。`sound.batch.samples` 是单声道计数。两条路线都保留实际采样率、驱动批次号、IIO 时钟和首尾时间戳。主机完成时间和 IIO 时间戳不作为硬件逐点采样时刻。

`raw` 和 `sound` 分别报告忙、收尾和清理失败状态。单设备共用一个队列，可同时容纳一项执行和一项等待。`health/ready` 使用新鲜特征、有效在途波形或新鲜完整波形作为设备就绪证据。

跨域来源按 corsOrigins 精确匹配。可选 webRoot 只提供静态文件与 SPA 回退，不能改变后端数据模型；路径穿越与越界符号链接被拒绝。

## 当前边界

当前服务提供实时观察与手动波形单批。Replay 的存储与回放接入留给下一阶段。波形模型已保留批次标识、采样率、原始样本、振动比例和时钟来源，便于未来的入库适配使用。
