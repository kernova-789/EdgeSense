# C++ 后端

当前后端以驱动 IIO 接口为依据，完整支持驱动的五种采集调度模式（`feature`、`raw`、`sound`、`alternating`、`off`）、自动模式下的 `raw` 与 `sound` 连续 IIO 波形流消费、三种手动单次采集、全部 19 项驱动参数在线配置，并通过独立的 `storage/` 模块接入同工作区的 [EdgeSense Replay](../../EdgeSense%20Replay/README.md) 历史数据库组件（提供异步批次入库、回执对账、多通道标定波形抽稀、趋势概览、诊断事件生命周期、独立 v3 切片导出与在线备份）。OTA 固件升级（`sensor_firmware_update`）在实机联调前暂留白。

驱动 ABI 以同一工作区的 [mems_driver IIO 实现](../../mems_driver/iio/ssf_mems_iio.c) 和型号描述为准。模块边界见[采集架构说明](docs/ACQUISITION_ARCHITECTURE_2026-11-09.md)。

## 模块与目录结构

| 目录 / 模块 | 职责 |
| --- | --- |
| `common/`、`domain/` | 文本与 UTC 微秒工具、服务/存储配置结构、设备状态、波形历史与操作报告 |
| `sensor/sensor.hpp`、`sensor/sensor.cpp` | 传感器层唯一业务门面（设备发现、观察、采集/配置入口与连续流控制器） |
| `sensor/catalog/` | 静态型号目录（XYZ / XYZS 属性表、特征通道、波形路由表与硬件量程枚举） |
| `sensor/iio/` | 底层 IIO 基础设施（sysfs/字符设备 I/O、协作锁、属性缓存、Buffer 会话与二进制扫描解码） |
| `sensor/feature/` | 特征路线（sysfs 特征观察、物理单位换算与手动单次特征触发刷新） |
| `sensor/waveform/` | 波形路线（振动/声音单批采集、连续自动流与手动同流复用、批次历史与参数校验） |
| `sensor/settings/` | 驱动参数配置（19 项调度/轮询/串口/时钟参数的校验、准入、无冲突顺序下发与波特率重连等待） |
| `storage/` | Replay 数据存储层（`mapper` 特征/波形编码映射、`ingestor` 有界异步入库队列与保留维护、`storage` 读写分离历史查询/绘图/事件/切片/备份服务） |
| `collector/` | 每设备拥有周期观察、串行操作队列与自动波形收流线程，非阻塞推送新采样至 `storage/` 并发布实时快照 |
| `api/` | JSON 配置文件解析、实时设备操作接口与 `/api/v1/history/*` 历史存储路由 |

`sensor/` 与 `storage/` 完全解耦互不引用。启用 `storage.enabled` 时，`StorageService` 按 Replay 规范分别持有写入连接（`open_or_create`）、维护连接（`existing`）、4 路并发只读查询连接池（`read_only`）以及独立的切片导出只读连接：采集线程仅执行 $O(1)$ 字节预算核算与去重入队，样本小端编码与 `append_batch` 事务提交均在后台写入线程完成，磁盘 I/O 与重型切片导出互不阻塞实时采集或交互查询。

## 构建与检查

在项目根目录执行，需要 Linux、C/C++17 编译器、CMake ≥ 3.20；测试需要 Python 3。CMake 默认通过 `EDGESENSE_REPLAY_SOURCE_DIR` 自动接入相邻 `EdgeSense Replay` 源码（也支持 `CMAKE_PREFIX_PATH` / `EdgeSenseReplay_DIR` 安装包接入）：

```bash
cmake -S backend -B backend/build -DCMAKE_BUILD_TYPE=Debug
cmake --build backend/build --parallel 4
ctest --test-dir backend/build --output-on-failure
```

仅部署构建可加 `-DBUILD_TESTING=OFF`。测试范围见 [tests/README.md](tests/README.md)。

### 配置字段速查

详见 [config.example.json](config.example.json)：

| 顶层字段 | 用途与默认值 |
| --- | --- |
| `schemaVersion` | 配置格式版本，必填且为 `1`。 |
| `iioRoot` | IIO 设备目录绝对路径，默认 `/sys/bus/iio/devices`。 |
| `host` / `port` | 监听地址与端口，默认 `127.0.0.1:8080`；端口 `0` 自动分配。 |
| `pollIntervalMs` / `staleAfterMs` | 观察间隔（默认 `1000` ms）与输入过期阈值（默认 `15000` ms）。 |
| `enableFeatureCapture` | 可选布尔值，默认 `false`，开启手动单次特征采集。 |
| `enableRawCapture` / `enableSoundCapture` | 可选布尔值，默认 `false`，开启对应路线自动流消费与手动单批采集。 |
| `enableConfiguration` | 可选布尔值，默认 `false`，开启 19 项驱动参数在线配置。 |
| `storage` | 可选对象；`enabled: true` 时启用 Replay 历史落库与 `/api/v1/history/*` 接口（需提供绝对路径 `directory`，可选 `exportDirectory`、`retentionSeconds`、`receiptRetentionSeconds`、`maxDatabaseBytes`、`minFreeBytes`、`maxQueueBatches`、`maxQueueBytes`）。 |
| `corsOrigins` / `webRoot` | 可选跨域白名单与前端静态构建目录。 |
| `sensors` | 传感器配置数组（1～16 项，含 `id`、`name`、`port`、`model`、`parent`）。 |

## HTTP 数据契约

可选 `monitoring` 配置提供具名操作员、机器和测点、工况记录及 Replay 告警。标准依据与开启方法见 [无模型监测开发报告](../docs/MONITORING_DEVELOPMENT_REPORT.md)。用于现场浏览时，设备写入通过环回地址或本机 HTTPS 反向代理进入 C++ 服务。

### 实时状态与设备操作

- `GET /api/v1/snapshot`、`GET /api/v1/sensors/<id>/telemetry`、`GET /api/v1/health/live`、`GET /api/v1/health/ready`
- `POST /api/v1/sensors/<id>/iio/operations`（支持单项 `(key, value)` 与组合 `settings` 映射）与 `GET /api/v1/sensors/<id>/iio/operations/<operation-id>`

### Replay 历史存储与分析接口（需 `storage.enabled = true`）

- `GET /api/v1/history/status`：入库队列账本（提交/重放/丢弃/重试计数）、磁盘/WAL 空间与批次回执水位。
- `GET /api/v1/history/series`：列出已存储的 `(sensorId, dataType, unit)` 系列时间范围、条数与波形编码。
- `GET /api/v1/history/records`：按时间窗口、测点、指标查询带诊断五态标签的记录（支持 `includePayload=false` 轻量投影）。
- `GET /api/v1/history/plot`：基于 `plot_signals` 单遍完成标量或多通道波形（如三轴 `x,y,z` 自动工程标定为 `m/s²`）的分桶最值抽稀与覆盖缺口计算。
- `GET /api/v1/history/overview`：时间桶统计趋势、覆盖率与跨系列去重异常汇总。
- `GET /api/v1/history/events`、`POST /api/v1/history/events`、`POST /api/v1/history/events/<id>/(revise|confirm|revoke|note)`、`GET /api/v1/history/events/<id>/evidence`：显式诊断事件生命周期与关联原始证据分页下钻。
- `POST /api/v1/history/maintain`、`POST /api/v1/history/slices`、`POST /api/v1/history/backups`：触发保留期维护，以及向受控 `exportDirectory` 导出自包含 v3 案例切片（可供 EdgeEcho 离线打开）或创建经过 SHA-256 与完整性校验的在线备份。
