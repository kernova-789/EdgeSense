# C++ 后端接入草案

状态：前端已实现模拟服务与 HTTP 适配层，C++ 服务尚未接入。此文档用于联调讨论，不固定 C++ 网络库、模型运行时或数据库。

## 通用约定

- API 前缀 `/api/v1`，JSON 使用 UTF-8；时间使用带时区的 ISO 8601 字符串；页面按北京时间显示。
- `sensor.id` 为稳定传感器配置标识，`port` 为机壳上可识别的 RS485 标签。型号由用户指定，测试连接只验证通信，不代表自动识别了型号。
- 当前适配层通过 `GET /snapshot` 每 3 秒获取统一快照。未来可以在 `EdgeApi.subscribe()` 中改为 WebSocket/SSE，不要求页面组件直接处理传输协议。
- 修改类接口成功后返回完整 `Snapshot`，供页面立即刷新。通信测试、IIO 操作和远程协助请求返回各自的独立结果。响应状态为 2xx，错误使用 4xx/5xx 和 `{ "message": "可理解的错误说明" }`。
- HTTP 请求超时 10 秒，后台长任务应尽快返回任务记录，不能让页面等到训练结束。
- 同源部署优先。跨域调试需要服务端授权对应 origin；正式认证与访问控制待后端方案确定。

## 当前页面使用的接口

| 方法 | 路径                                       | 请求                                                              | 成功响应                                |
| ---- | ------------------------------------------ | ----------------------------------------------------------------- | --------------------------------------- |
| GET  | `/snapshot`                                | 无                                                                | `Snapshot`                              |
| GET  | `/sensors/:id/telemetry`                   | 无                                                                | `SensorTelemetry`                       |
| POST | `/sensors/:id/iio/operations`              | `IioWriteRequest`                                                 | `IioOperation`（可立即为 running）      |
| GET  | `/sensors/:id/iio/operations/:operationId` | 无                                                                | `IioOperation`                          |
| PUT  | `/sensors/:id/config`                      | `SensorConfig`                                                    | `Snapshot`                              |
| POST | `/sensors/:id/test`                        | `SensorConfig`                                                    | `{ success: boolean, message: string }` |
| POST | `/sensors/:id/monitoring`                  | `{ enabled: boolean }`                                            | `Snapshot`                              |
| POST | `/learning`                                | `{ sensorId, mode }`                                              | `Snapshot`，包含新任务                  |
| POST | `/learning/:id/cancel`                     | `{}`                                                              | `Snapshot`                              |
| POST | `/sensors/:id/models`                      | `{ route: "raw" \| "feature", source: "generic" \| "dedicated" }` | `Snapshot`                              |
| POST | `/machines`                                | `Machine`，新建时 `id` 为空                                       | `Snapshot`                              |
| POST | `/diagnostics`                             | `DiagnosticTask`，新建时 `id` 为空                                | `Snapshot`                              |
| POST | `/alarms/:id/acknowledge`                  | `{}`                                                              | `Snapshot`                              |

完整 TypeScript 定义在 `src/domain.ts` 和 `src/api/types.ts`。生产接入时模型选择接口应扩展为具体 `modelId`、版本与绑定信息，任务创建应加入幂等键，配置保存应加入版本号以拒绝跨客户端过期修改。

## 快照结构

```typescript
interface Snapshot {
  sensors: Sensor[];
  machines: Machine[];
  tasks: DiagnosticTask[];
  jobs: LearningJob[];
  alarms: Alarm[];
  operations: Operation[];
  capabilities: SensorCapability[];
  updatedAt: string;
  jointAvailable: boolean;
  diagnosticReports?: DiagnosticReport[];
  faultTypes?: FaultType[];
}
```

`capabilities` 提供可选择的型号、名称、说明、是否可用、波特率列表和采样率列表。当前页面按该列表生成型号和参数选项，未来可扩展量程、单位、支持的数据通道及功能配置 schema。型号不支持的能力不能靠前端猜测。

`Sensor` 包含基础配置、`online`、`monitoring`、当前采集 `phase`、当前指标，以及原始振动和特征两条路线的模型绑定、结果与时间。温度为 °C，加速度有效值为 g；其他物理量及单位需要联调确认。

`models.raw` 和 `models.feature` 各有 `source`、`version`、`ready`、可选 `sampleRate`、`learnedAt`。原始振动模型要求采样率匹配；生产兼容性判断还需要轴数、窗口长度、特征版本、归一化方式、传感器标定和测点绑定。当前实现只覆盖已有界面所需的采样率检查。

## 采集与诊断

| mode          | 采集行为                     | 模型                     |
| ------------- | ---------------------------- | ------------------------ |
| `raw`         | 原始振动                     | 原始振动模型             |
| `feature`     | 特征                         | 特征模型                 |
| `alternating` | 同一个传感器交替采集两类数据 | 两个模型分别接收各自数据 |

交替采集周期、串口调度、队列和推理均在后端完成。`phase` 只说明当前采集路线，不表示另一模型故障。前端展示各路线的最近结果和更新时间。

双模式需要两条路线都具有可用模型才允许完整启用。任一路线存在有效异常结果时显示偏离正常；仅当两条路线均有有效正常结果时显示正常。缺数据、离线、暂停或结果过期显示等待数据。当前演示的新鲜度门限为 15 秒，后续应由模型与采集策略提供。前端与服务断连时，机器健康显示等待数据。

更换采样率需要重新验证原始振动模型。更换型号或安装测点需要重新评估专用模型。改变采集方式后，停用不参与的新路线，保留模型资产与历史记录。

修改波特率时由后端执行传感器改参、串口重新配置、必要的设备保存/重启、连接校验。后端必须返回实际生效结果；前端不能仅在本地改下拉框后宣布真实通信成功。

## 多类型诊断结果

AI 诊断页的展示契约为可选字段，不改变原有监测与模型选择接口。完整类型在 `src/diagnostics/types.ts`，页面说明见 [DIAGNOSTICS.md](DIAGNOSTICS.md)。

```typescript
diagnosticReports: [
  {
    sensorId: "sensor-1",
    at: "2026-10-23T00:00:00Z", // 实际诊断输入对应的时间，不用轮询时间续期
    mode: "alternating",
    sampleRate: 5333.4,
    state: "attention", // normal / attention / critical / pending
    simulated: false,
    findings: [
      {
        id: "finding-1",
        code: "vibration.x.high", // 字符串，可继续扩展
        label: "X 轴振动超标", // 可选；否则从 faultTypes 目录查找
        severity: "attention", // attention / critical
        summary: "X 轴振动幅度偏离已学习的正常工况。",
        sources: ["raw"], // 当前配置中的有效输入路线
        evidence: [
          {
            label: "判断依据",
            value: "由后端提供的物理量或比较结果",
            reference: "正常工况基线",
          },
        ],
        advice: ["由后端提供与实际结果匹配的建议。"],
      },
    ],
  },
];
```

`faultTypes?: FaultType[]` 可提供 `{ code, label, description, group, axis? }`，`group` 为 `vibration / temperature / stability / other`，`axis` 可为 `X / Y / Z`。未在目录中的代码仍显示结果名称或代码。正常与等待状态的 `findings` 为空；异常状态应带至少一项结果。暂未提供分类时省略报告，前端显示等待分类，不将既有的 `Health` 异常标记自动解释为某种具体故障。

当前前端拒绝超过 15 秒、远期超过 3 秒、模式或采样率不匹配、输入路线不再有效及结构不完整的报告。正式接入需继续扩展配置修订和模型身份校验，并按设备采集周期定义有效期。具体异常类型、阈值、推理算法和分类模型尚未实现；模拟模式只提供界面示例。

## 正常工况学习

用户确认机器处于正常工况后开始。选择 `alternating` 时分别训练两个模型，不合并为单个模型。模拟版本约 30 秒演示完成，真实训练耗时和进度由后端决定。

当前 `LearningJob` 保存任务 ID、传感器、模式、采样率、开始时间、进度以及 `running / completed / cancelled`。阶段按模拟进度推导；真实接入时需要扩展明确阶段、两条路线的独立进度、失败状态、错误码、数据质量、模型产物 ID 和评估结果。

开始学习和取消学习不覆盖已有模型。完成后由用户启用新模型。生产双模型启用应有一致性处理：一条模型失败时保留旧配置，不能静默宣称双模式已就绪。

## 多传感器

`DiagnosticTask.strategy = aggregate` 表示每个传感器分别诊断后汇总。任务明确指定机器和传感器 ID，不默认把所有传感器合并。

`joint` 表示多个测点共同输入一个模型，目前入口保留且禁用。启用需要扩展任务数据契约及训练页面，不能仅把 `jointAvailable` 改为 true；需同时明确时钟、采样同步、缺失通道、参与测点变化及训练数据对齐等后端能力。

## 演示与真实环境边界

默认 `mock` 模式在浏览器内运行模拟定时器，数据保存在 localStorage，关闭页面即停止。刷新时未完成的学习标记为取消，防止伪装成后台仍在训练。

`http` 模式由 HTTP 适配器读取服务数据，连接失败不回退演示。运行总览的旧趋势组件仍是显式标记的示例趋势。传感器详情已使用下面的遥测契约绘制原始批次、FFT 和特征历史；这些接口的 C++ 实现尚未接入。模型导入接口仍待设计。

当前未提供 C++ 代码，也没有真实训练程序、传感器通信、NPU 加速、身份认证或固件更新。任何真实设备写入前都需要完成后端的参数和模型兼容性校验。

## 传感器遥测与 IIO 配置任务

新增类型定义在 `src/telemetry/types.ts`，IIO 白名单和特征元数据在 `src/telemetry/iio.ts`。实现来源及驱动边界见 [IIO_DRIVER_REFERENCE.md](IIO_DRIVER_REFERENCE.md)，页面操作见 [SENSOR_WORKSPACE.md](SENSOR_WORKSPACE.md)。

详情页每次只为当前传感器发起一个 `GET /sensors/:id/telemetry`，完成后约 1 秒再读，隐藏页面暂停读取、切接口取消旧请求。这个接口必须读取**服务聚合缓存**，不能每次 HTTP 请求都逐项读取会占用串口的波特率、采样率、固件版本等属性。由唯一采集服务持有 IIO buffer 消费权；图表不单独请求驱动。原始与特征设备必须按父设备/实际端口配对，不能只根据同名 IIO `name` 或编号相邻猜测。

返回 `SensorTelemetry`：

```typescript
{
  sensorId: string;
  source: "device"; // 真实服务必须为 device
  model: "xyzs" | "xyz";
  revision: string; // 当前配置修订，遥测更新不应改变它
  receivedAt: string; // 服务聚合快照时间，ISO 8601
  mapping: {
    featureDevice: string | null; // 实际发现的 iio:device/sysfs 标识
    rawDevice: string | null;
    featureName: string;
    rawName: string;
  }
  attributes: Record<
    string,
    {
      value: string | null; // sysfs 文本，不带换算单位
      at: string; // 最近真正读回此属性的时间
      error?: string; // ENODATA 等不能用零替代
    }
  >;
  features: Array<{
    at: string; // 同一轮完整特征快照的时间
    values: Record<string, number | null>; // 已换算成元数据定义的显示单位
  }>;
  rawBatch: RawBatch | null;
}
```

`attributes` 的键为设备类型与真实属性路径组合，例如 `feature/sensor_baudrate`、`feature/sensor_sampling_rate_index`、`raw/buffer/enable`。服务没有暴露或无法读取的属性使用 `null` 与错误说明，不伪造成功读回。`features` 最多 120 份、时间严格递增、无效通道为 null；不能以主机某个定时器时间给旧缓存重复打上新采样时间。

`RawBatch` 包含唯一 `id`、`at`、本批确认的 `sampleRate`、`expectedSamples: 1024`、`complete`、`unit: "m/s²"` 和 `axes: {x:number[],y:number[],z:number[]}`。`quality` 包含 `sequenceGaps`、`crcErrors`、`bufferDrops`、`ignoredBytes`、`drainSequenceGaps`、`drainCrcErrors`。前端要求全部为零，三个轴各有 1024 个有限样本才绘制和计算 FFT。服务必须先根据扫描布局解析 buffer，验证逐包/样本序号并切出单批；仅有驱动窗口总计数不够证明这一个批次完整。配置修改使旧批失去当前适用性时清空；仅进入交替的特征阶段可保留最近完整批，但保留原始时间与采样率。

写入请求示例：

```json
{
  "key": "feature/sensor_baudrate",
  "value": "128000",
  "expectedRevision": "sensor-1:revision-17"
}
```

服务检查当前操作来源及访问权限（本机操作或已授权远程会话）、接口归属、属性白名单、型号能力、范围、min/max、buffer/扫描布局约束、任务/学习互斥与修订版本，拒绝任意 sysfs 路径。过期修订应返回冲突错误；不要静默覆盖另一客户端的更新。真实内核属性可用性以实际设备为准，前端元数据仅提供显示和第一层校验。

提交成功立即返回 `IioOperation`，不等待串口写操作结束：

```typescript
{
  id: string;
  sensorId: string;
  key: string;
  value: string;
  state: "queued" | "running" | "succeeded" | "failed";
  message: string;
  submittedAt: string;
  finishedAt?: string;
  error?: string;
  result?: SensorTelemetry;          // 完成后的读回快照
}
```

前端约每 700ms 查询任务。HTTP 单次请求超时仍为 10 秒，底层任务可以超过 8 秒乃至当前采集窗口；浏览器请求取消不能取消已受理的硬件任务。任务查询必须校验 `sensorId`，按接口隔离。只有写后读回并确认才标记 `succeeded`、提升 revision，并同步 `/snapshot` 中相应配置和模型兼容性。读回失败时不能断言硬件一定没有改变，应返回明确失败/待确认说明，更新服务缓存后供用户核对。采样率、模式及特征布局修改还需协调旧模型、缓存和数据流，不能只改一个 sysfs 字符串。

当前固件操作明确未开放。服务也应拒绝 `sensor_firmware_update`，直到镜像来源、上传与校验、型号匹配、独占升级及恢复方案已完成联调。

## 硬件部门远程协助

客户无需登录账号。协助申请绑定 C++ 服务提供的**终端固定身份**，技术支持据此定位实体开发板，再由客户确认限时的网页操作会话。当前仅实现客户侧前端、演示和 HTTP 接口，生产设备注册、通知、公司工作台及远程转发通道仍待实现。

| 方法 | 路径                                                        | 请求                                           | 成功响应                                    |
| ---- | ----------------------------------------------------------- | ---------------------------------------------- | ------------------------------------------- |
| GET  | `/device/identity`                                          | 无                                             | `DeviceIdentity`                            |
| GET  | `/support/requests/current`                                 | 无                                             | 本终端最近的 `SupportTicket` 或 JSON `null` |
| POST | `/support/requests`                                         | `SupportSubmission`                            | `SupportTicket`                             |
| GET  | `/support/requests/:id`                                     | 无                                             | `SupportTicket`                             |
| POST | `/support/requests/:id/remote-sessions/:sessionId/decision` | `{ deviceId, decision: "allow" \| "decline" }` | `SupportTicket`                             |
| POST | `/support/requests/:id/stop`                                | `{ deviceId }`                                 | 已撤销授权并关闭的 `SupportTicket`          |

完整类型见 `src/support/types.ts`，接线见 `src/api/http.ts`。提交必填 `deviceId / assistance / clientRequestId`，其中 `assistance` 是 `remote_console / contact`。`deviceId` 来自设备服务，不是客户浏览器生成；后端根据可信本机配置绑定并核对，不能直接信任客户端任意填写的目标编号。幂等范围按设备确定，不能要求客户先有账号。

`SupportTicket` 除工单处理与通知状态外，包含 `deviceId / assistance / remote`。工单登记、通知送达、人员接单、连接建立是不同状态。`remote: null` 表示尚无会话邀请；会话中明确绑定终端、申请、技术人员、网页范围、操作权限和到期时间。

每台终端同时最多一个未结束申请。相同 `clientRequestId` 和相同内容重试返回原申请；相同键不同内容或已有其他未结束申请返回 409，已有申请可通过 current 接口恢复。身份不可确认时前端禁止提交；返回的终端/会话归属不匹配时拒绝采用。

联系人最多 60 字、联系方式最多 120 字，问题描述 5–2000 字。用户可取消附带状态摘要，`diagnostics` 此时省略；终端编号仍为申请的必要信息。状态摘要来自最近设备快照，不表示重新执行 IIO 读回。

终端身份注册、跨网络路由、会话字段示例、权限撤销、设备端执行约束和演示边界详见 [无客户账号的终端远程协助](REMOTE_ASSISTANCE.md)。
