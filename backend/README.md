# C++ 后端

当前实现开发指南阶段 0～2 的首版只读服务：设备发现、按物理父设备配对、温度等特征单值读取、独立采集线程、缓存、快照/遥测 HTTP、可控退出。默认监听 `127.0.0.1:8080`，不写 sysfs，不抢占串口或消费 IIO buffer。

单位规则为 **raw/offset/scale → IIO 标准单位 → 明确的业务单位**。温度先得到毫摄氏度再转 °C，速度先得到 m/s 再转 mm/s。声音等自定义通道存在手册/驱动冲突，先保留原始证据，不输出假定为已确认的 Pa/dB；详见 [单位约定](docs/UNITS.md)。

通道定义按型号独立放在 [XYZ](sensor/models/xyz.cpp) 和 [XYZS](sensor/models/xyzs.cpp)，由 [channels_for_model](sensor/channels.cpp) 查表取得；共有的单轴特征复用一个辅助函数。型号差异不放在 `observe_sensor()` 的通用读取流程中。新增通道表时在该入口登记；设备发现规则和配置支持范围仍需分别核对，当前仍只支持 XYZ/XYZS。

[领域类型](domain/types.hpp) 区分返回数据 `Result::data`、属性文本 `Attribute::text`、换算值 `Quantity::output_value` 和设备目录 `*_path`。单通道不再重复保存时间，遥测的通道 `at` 统一取本轮 `Observation::feature_at`，不表示逐项 sysfs 读取是同步采样。属性读取时间、UTC 结果时间、样本年龄和单调计时基准继续分别保存，用于证据展示及过期判断；API JSON 字段名保持原有契约。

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

配置中 `baudRate/sampleRate` 是本机期望值，首版不执行慢速串口读回，`configurationConfirmed:false` 明确这一点。配置文件变化后重启服务；修订来自传感器配置的稳定指纹，正常遥测不改变修订。`pollIntervalMs` 是用户态观察间隔，不改变采样率或驱动轮询策略。

### 配置字段速查

标准 JSON 不支持注释，因此将 [config.example.json](config.example.json) 的字段说明放在这里。未填的可选项使用代码默认值。

| 顶层字段 | 用途与默认值 |
| --- | --- |
| `schemaVersion` | 配置格式版本，必填且为 `1`。 |
| `iioRoot` | IIO 设备目录绝对路径，默认 `/sys/bus/iio/devices`。 |
| `host` / `port` | 监听地址与端口，默认 `127.0.0.1:8080`；端口 `0` 自动分配。 |
| `pollIntervalMs` | 每只设备采集完成后的等待时间，默认 `1000` ms。 |
| `staleAfterMs` | 输入过期阈值，默认 `15000` ms，不能小于观察间隔。 |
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

快照和遥测只读取缓存，不发起 IIO 读取。`latestValues` 是新增的逐通道观察结果，包含 raw、scale、offset、IIO 值/单位、业务值/单位和错误；当前前端尚不直接展示此扩展对象。快照 `rms` 明确定义为 X 轴普通加速度 RMS，单位 m/s²。

逐项 sysfs 读取不保证同轮，因此 `coherent:false`、`features:[]`、`rawBatch:null`。新鲜度根据真实 `sensor_sample_age_ms` 和单调经过时间判断，缺失/解析失败/离线/过期输出 null，旧缓存不会靠 HTTP 请求续期。没有模型时报告未知，监测能力不可用。

前端构建/启动时设置 `VITE_DATA_SOURCE=http`、`VITE_API_BASE_URL=http://127.0.0.1:8080`（不要在 base 后再写 `/api/v1`）。开发页 origin 必须列入 `corsOrigins`，例如 `http://localhost:5173` 与 `http://127.0.0.1:5173` 是两个不同 origin。HTTP 失败不会回退 mock。

如同源托管已有前端构建，在本机配置设置 `webRoot` 为 `frontend/dist` 的绝对路径；局域网使用时显式设置 `host` 并按实际网络配置访问地址。静态资源的 SPA 回退不覆盖 `/api`，路径穿越和越界符号链接拒绝访问。

`health/live` 表示进程响应；`health/ready` 在全部配置传感器具有新鲜可换算值时返回 200，否则返回 503 和降级计数。一只离线时其他采集线程继续工作，不应以此不断重启整个服务。

## 当前边界与下一步

配置、监测开关、训练、模型、资产修改、远程协助和固件写接口目前统一拒绝，返回 501 和说明，不伪装执行成功。GET 未实现接口返回 JSON 404。前端部分功能开关尚未接入页面门禁，读取可联调不代表所有按钮可用。

下一阶段按指南加入单一所有者的 feature/raw buffer、真实扫描解码和完整批次，再加入带权限/修订/读回的配置任务、Replay 持久化、模型和诊断。没有接入真实训练程序、生产认证、systemd 部署或板端长测。

主机临时 sysfs 测试只能证明用户态行为；真实设备映射、读数、目标板 ABI、通信稳定性和掉电恢复需要板端验证。配置支持替换 `iioRoot` 仅用于明确标记的开发夹具，不能把合成输入当作实测结果。

共享契约见 [API.md](../docs/API.md)，完整目标与阶段见 [开发指导](../docs/BACKEND_DEVELOPMENT_GUIDE.md)。
