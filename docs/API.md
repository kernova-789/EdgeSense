# C++ 后端接入草案（历史记录）

2026-11-24 起，当前后端接口见 [后端说明](../backend/README.md#http-数据契约)。声音状态与批次质量字段已按当前驱动的波形 ABI 更新。

状态：C++ 提供 snapshot/telemetry、健康检查、型号属性和能力门禁，并增加 XYZS 单批声音任务与 buffer 收流。配置 `enableSoundCapture` 默认 `false`，保留只读运行；显式启用后仅开放声音单批入口。实现与验证记录见 [声音开发记录](BACKEND_SOUND_REPORT.md)，板端接入待验收。其他配置写入、训练和平台能力仍未实现。此文档用于联调讨论，不固定模型运行时或数据库。

完整分阶段范围见 [开发计划](BACKEND_NEXT_STAGE_PLAN.md)。声音任务使用独立 `soundBatch`；可变振动长度、完整特征帧和长期历史仍待实现。

## 首版只读服务范围

运行见 [backend/README.md](../backend/README.md)。GET `/snapshot`、`/sensors/:id/telemetry` 读取采集缓存；`/health/live` 返回存活，`/health/ready` 根据有效特征或声音路线返回 200 或 503。声音任务只在显式启用后受理；其余修改请求返回 501，未知 GET 返回 JSON 404，不伪造任务成功。

遥测额外提供 `latestValues`，逐通道含 `raw/scale/offset/iioValue/iioUnit/value/unit/at/error`。单位先按 IIO 标准解释再换算；自定义声音/频谱单位未确认时物理值 null。逐项 sysfs 读取不具备同轮保证，因此首版 `coherent:false`、`features:[]`、`rawBatch:null`，没有生成假历史或波形。

快照 `configurationConfirmed:false` 表示波特率和采样率仍为本机配置期望值；独立属性中的驱动读回不会自动确认整份配置。`rmsDefinition` 明确当前总览为 X 轴普通加速度 RMS。`serviceCapabilities.readOnly` 随声音服务开关变化；即使为 `false`，仍逐项检查动作能力，不能认为通用写接口全部开放。以下完整接口表仍含产品目标契约，不代表当前 C++ 服务全部提供。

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

完整 TypeScript 定义在 `frontend/src/domain.ts` 和 `frontend/src/api/types.ts`。普通配置已支持可选 `revision`（提交时为期望修订，成功后服务递增）；模型 ID、版本与任务幂等仍需服务共同落实，见本文末尾约定。HTTP 快照及普通修改响应通过 `frontend/src/api/validation.ts` 校验核心结构，未知可选字段保留。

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
  serviceCapabilities?: ServiceCapabilities;
  diagnosticReports?: DiagnosticReport[];
  faultTypes?: FaultType[];
}
```

`capabilities` 提供可选择的型号、名称、说明、是否可用、波特率列表和采样率列表。当前页面按该列表生成型号和参数选项，未来可扩展量程、单位、支持的数据通道及功能配置 schema。型号不支持的能力不能靠前端猜测。

`Sensor` 包含基础配置、`online`、`monitoring`、当前采集 `phase`、当前指标，以及原始振动和特征两条路线的模型绑定、结果与时间。温度为 °C。`rmsUnit?: "g" | "m/s²"` 指定快照加速度单位；兼容旧快照时缺省为 g，页面统一换算为 m/s²。缺失指标可返回 null，不使用零代替。其他物理量按能力 / 特征元数据确认。

`models.raw` 和 `models.feature` 各有 `source`、`version`、`ready`、可选 `sampleRate`、`learnedAt`。原始振动模型要求采样率匹配；生产兼容性判断还需要轴数、窗口长度、特征版本、归一化方式、传感器标定和测点绑定。当前实现只覆盖已有界面所需的采样率检查。

## 阶段 1 的能力与声音只读状态

快照和遥测均带有 `serviceCapabilities`，每只快照传感器及遥测带有 `deviceCapabilities`。前端类型使用可选字段兼容演示数据；真实服务缺少能力时不开放写操作。阶段 1 的所有动作能力为 `false`。现在只有显式启用的声音任务可执行；读到声音状态仍不表示该实例当前能够触发声音采集。

```typescript
interface ServiceCapabilities {
  readOnly: boolean;
  configuration: boolean;
  learning: boolean;
  history: boolean;
  remoteSupport: boolean;
  iioWrite?: boolean;
  soundCapture?: boolean;
  rawCapture?: boolean;
  firmwareUpdate?: boolean;
  monitoring?: boolean;
  assetManagement?: boolean;
  alarmAcknowledgement?: boolean;
}
interface CapabilityState {
  supported: boolean; // 型号接口是否支持
  available: boolean; // 当前服务和设备是否允许执行
  reason: string;
}
interface DeviceCapabilities {
  configuration: CapabilityState;
  rawCapture: CapabilityState;
  soundCapture: CapabilityState;
  firmwareUpdate: CapabilityState;
  featureHistory: CapabilityState;
}
```

例如，XYZ 的 `soundCapture` 为 `{supported:false, available:false, reason:"model_not_supported"}`；XYZS 缺少 sound 节点时为 `{supported:true, available:false, reason:"device_missing"}`。接口和状态正常但本阶段尚未实现执行时，原因为 `service_not_implemented`；状态解析失败可返回 `invalid_sound_status`。支持状态与当前可执行状态独立，不能仅凭一个缺失文件永久判定型号不支持。

遥测的 `attributeCapabilities` 以 `role/path` 为键，描述已知属性清单。它与保存读回文本的 `attributes` 分开：

```typescript
interface AttributeCapability {
  supported: boolean;
  present: boolean | null; // true 已读到文本；false 确认缺失；null 型号不支持或存在性未确认
  access: "read" | "readwrite" | "write";
  readPolicy: "periodic" | "session" | "slow" | "never";
  required: boolean;
  reason: string;
}
interface SoundStatus {
  active: boolean;
  packets: number;
  sequenceGaps: number;
  crcErrors: number;
  ignoredBytes: number;
  bufferDrops: number;
  captures: number;
  error: number; // 0 或驱动负 errno
}
```

只写命令在能力清单中可见，但不会出现在读回值 `attributes` 中；后端只检查入口存在性。角色存在时，已支持但缺失的可读属性保留 `value:null` 和错误，`present:false`；整个角色缺失时通过属性能力说明，不产生读回值。型号不支持的属性为 `supported:false`、`present:null`。非 ENOENT 读取失败不能确认文件存在性，`present` 保持 null；成功读到但格式错误的文本仍为 `present:true`，另记录解析错误。未声明路径不会被递归扫描。

`periodic` 每轮观察读取；`session` 的成功值按设备身份缓存；`slow` 的成功值每 30 秒刷新；`never` 不读取。失败下一轮重试，缓存命中保留真正读回时的 `at`。身份变化、重连或配置修订变化后重建缓存。

XYZS 的 `soundStatus` 来自 `sound/sound_capture_status` 的八个字段。格式不完整、重复或数值越界时为 `null`，原始属性文本与 `invalid_sound_status` 错误仍可查看；该错误不阻断独立的温度/振动特征观察。XYZ 或缺失声音设备时也为 `null`，原因通过能力和映射区分。计数是驱动状态，不能用其变化证明本服务采集到完整声音批次。

## XYZS 声音单批任务

本机配置 `enableSoundCapture:true` 后，`serviceCapabilities.readOnly=false`、`soundCapture=true`；`configuration`、`iioWrite`、`rawCapture`、`firmwareUpdate` 等仍为 `false`。实例是否能够受理还需查看 `deviceCapabilities.soundCapture.available/reason`。型号支持、服务实现和当前实例状态相互独立。

新版驱动适配后，手动任务只管理声音 Buffer，不切换采集模式、不等待振动空闲，已有 feature/raw Buffer 可以保持启用。声音 Buffer 已被其他消费者启用仍拒绝接管。调度状态缺失/无效时拒绝声音动作；`sound` 自动模式或交替模式启用声音路线时返回 409、`automatic_sound_active`，由设备配置方预先停用自动声音，服务不修改模式或路线开关。交替配置尚未生效返回 `driver_configuration_pending`。这是当前单批流归属约束，没有新增自动声音消费或模式设置 API。

POST `/api/v1/sensors/:id/iio/operations` 仅接受声音入口：

```json
{
  "key": "feature/sensor_sound_capture",
  "value": "1",
  "expectedRevision": "cfg-current",
  "expectedDeviceGeneration": "current-generation",
  "clientRequestId": "sound-request-0001"
}
```

修订和设备代次从当前遥测取得。`clientRequestId` 标识一次用户意图，同一传感器、相同请求标识及相同参数返回原任务；相同标识配不同参数拒绝。幂等仅在当前服务进程中有效，进程重启后不自动补发旧触发。

每只设备最多一项执行、一项等待，超出返回 409；不同设备独立执行。每只设备在一个服务进程中最多保留 1024 项任务记录，达到预算后新请求返回 429，不淘汰幂等记录再重发旧采集。原请求仍可重复查询，重启服务后旧任务不会被自动恢复执行。

提交返回独立任务记录，HTTP 不等待同步内核采集完成。GET `/api/v1/sensors/:id/iio/operations/:operationId` 查询该传感器的任务。浏览器停止轮询不取消已受理采集；超时后先查询/确认原任务，不自动再次提交新的请求标识。声音触发不提升配置修订。

终态任务保留 `batchId`、`error/errorDetail` 与 `evidence`。证据包含保存的设置、实际布局和时钟、前后驱动状态、触发是否尝试/成功、收到的记录/字节数及恢复错误。服务只缓存最近一批有效样本；任务的 `result` 仅在当前缓存仍是它的批次时返回，不把另一任务的新批次当作旧任务结果。

遥测新增 `deviceGeneration` 和可空 `soundBatch`，`/snapshot` 不携带样本数组：

```typescript
interface SoundBatch {
  id: string;
  operationId: string;
  revision: string;
  deviceGeneration: string;
  at: string; // 服务确认完成时间，不是硬件逐点采样起点
  timeBasis: "host_completed";
  sampleRate: 16000;
  expectedSamples: 4096;
  unit: "count";
  complete: true;
  samples: number[]; // 恰好 4096 个 s32 整数，未标定
  sourceClock: string;
  firstIioTimestampNs: string; // 十进制文本，避免 JS 丢失精度
  lastIioTimestampNs: string;
  quality: {
    packets: 64;
    sequenceGaps: 0;
    crcErrors: 0;
    ignoredBytes: 0;
    bufferDrops: 0;
    driverError: 0;
    receivedSamples: 4096;
  };
}
```

只有同步触发成功、完整性校验通过、设备身份未变化且恢复成功后才发布新的批次。失败任务保留原因及会话证据，不把缺样补成零；恢复失败的设备拒绝后续冲突操作。批次显示依据自身质量和完成时间，不受特征 `fresh=false` 直接否决；保留旧批次时仍显示它的原始时间。

前端用相对时间 `i / sampleRate` 展示单通道计数波形，幅值谱仍为 count。JSON/CSV 导出包含全部样本及来源/质量信息。该数据没有声压标定，不以 Pa、dB SPL 或总览 `Sensor.sound` 表示。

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

AI 诊断页的展示契约为可选字段，不改变原有监测与模型选择接口。完整类型在 `frontend/src/diagnostics/types.ts`，页面说明见 [DIAGNOSTICS.md](DIAGNOSTICS.md)。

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

当前前端拒绝超过有效期（`Sensor.validForMs?`，缺省 15 秒）、远期超过 3 秒、模式或采样率不匹配、输入路线不再有效及结构不完整的报告。报告可携带 `configRevision?` 和 `modelBindings?: Partial<Record<Route, { id?: string; version: string }>>`；提供时逐项匹配当前传感器修订及模型，旧结果拒绝显示。正式有效期及设备 / 浏览器时钟偏差需按采集周期确认。具体异常类型、阈值、推理算法和分类模型尚未实现；模拟模式只提供界面示例。

## 正常工况学习

用户确认机器处于正常工况后开始。选择 `alternating` 时分别训练两个模型，不合并为单个模型。模拟版本约 30 秒演示完成，真实训练耗时和进度由后端决定。

`LearningJob.state` 为 `queued / running / completed / failed / cancelling / cancelled`；`stage?` 为 `queued / collecting / quality / training / evaluating / finished`，由服务明确返回，页面不按百分比推断阶段。缺少阶段、质量摘要 `qualitySummary?` 或评估摘要 `evaluationSummary?` 时显示未提供。

`routeResults?: Partial<Record<Route, { state: "pending" | "succeeded" | "failed"; modelId?: string; error?: string }>>` 表达两条路线独立结果；`message?` 为失败或处理中原因，`retryable?` 决定重新学习入口。失败任务中成功路线仍可显式启用，失败路线不覆盖旧模型。取消接口受理可以先返回 `cancelling`，仅最终 `cancelled` 表示任务已结束。未带分路线结果的旧 `completed` 任务保留兼容。

开始学习和取消学习不覆盖已有模型。完成后由用户启用新模型。生产双模型启用应有一致性处理：一条模型失败时保留旧配置，不能静默宣称双模式已就绪。

## 多传感器

`DiagnosticTask.strategy = aggregate` 表示每个传感器分别诊断后汇总。任务明确指定机器和传感器 ID，不默认把所有传感器合并。

`joint` 表示多个测点共同输入一个模型，目前入口保留且禁用。启用需要扩展任务数据契约及训练页面，不能仅把 `jointAvailable` 改为 true；需同时明确时钟、采样同步、缺失通道、参与测点变化及训练数据对齐等后端能力。

## 演示与真实环境边界

默认 `mock` 模式在浏览器内运行模拟定时器，数据保存在 localStorage，关闭页面即停止。刷新时未完成的学习标记为取消，防止伪装成后台仍在训练。

`http` 模式由 HTTP 适配器读取服务数据，连接失败不回退演示。运行总览的旧趋势组件仍是显式标记的示例趋势。传感器详情已有原始批次、FFT 和特征历史契约；首版 C++ 遥测只返回单值观察及属性缓存，原始批次与同步特征历史尚未接入。模型导入接口仍待设计。

当前 C++ 代码提供 IIO 特征观察、HTTP 和受控声音单批任务；仍没有真实训练程序、NPU 加速、生产身份认证或固件更新。特征/振动 buffer 消费和长期持久化尚待接入，其他写入能力仍需各自完成参数、权限、修订和模型兼容性校验。

## 传感器遥测与 IIO 配置任务

新增类型定义在 `frontend/src/telemetry/types.ts`，IIO 白名单和特征元数据在 `frontend/src/telemetry/iio.ts`。实现来源及驱动边界见 [IIO_DRIVER_REFERENCE.md](IIO_DRIVER_REFERENCE.md)，页面操作见 [SENSOR_WORKSPACE.md](SENSOR_WORKSPACE.md)。

详情页每次只为当前传感器发起一个 `GET /sensors/:id/telemetry`，完成后约 1 秒再读，隐藏页面暂停读取、切接口取消旧请求。这个接口必须读取**服务聚合缓存**，不能每次 HTTP 请求都逐项读取会占用串口的波特率、采样率、固件版本等属性。由唯一采集服务持有 IIO buffer 消费权；图表不单独请求驱动。原始与特征设备必须按父设备/实际端口配对，不能只根据同名 IIO `name` 或编号相邻猜测。

返回 `SensorTelemetry`：

```typescript
{
  sensorId: string;
  source: "device"; // 真实服务必须为 device
  model: "xyzs" | "xyz";
  revision: string; // 当前配置修订，遥测更新不应改变它
  deviceGeneration?: string; // 本服务代次中的实际设备身份，重连/替换后变化
  receivedAt: string; // 服务聚合快照时间，ISO 8601
  mapping: {
    featureDevice: string | null; // 实际发现的 iio:device/sysfs 标识
    rawDevice: string | null;
    featureName: string;
    rawName: string;
    soundDevice?: string | null;
    soundName?: string | null;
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
  serviceCapabilities?: ServiceCapabilities;
  deviceCapabilities?: DeviceCapabilities;
  attributeCapabilities?: Record<string, AttributeCapability>;
  soundStatus?: SoundStatus | null;
  soundBatch?: SoundBatch | null;
  latestValues?: Record<string, {
    raw: number | null;
    scale: number | null;
    offset: number | null;
    iioValue: number | null;
    iioUnit: string | null;
    value: number | null;
    unit: string | null;
    at: string;
    error?: { code: string; message: string; errno: number };
  }>;
}
```

`attributes` 的键为设备类型与真实属性路径组合，例如 `feature/sensor_baudrate`、`feature/sensor_sampling_rate_index`、`raw/buffer/enable`。已声明、当前角色存在但无法读取的属性使用 `null` 与错误说明；只写入口不产生读回值。`latestValues` 用于当前单值展示，当前 C++ 服务仍返回 `features:[]`、`rawBatch:null`，尚未生成完整帧或批次。后续 `features` 最多 120 份、时间严格递增、无效通道为 null；不能以主机某个定时器时间给旧缓存重复打上新采样时间。

`RawBatch` 包含唯一 `id`、`at`、本批确认的 `sampleRate`、`expectedSamples: 1024`、`complete`、`unit: "m/s²"` 和 `axes: {x:number[],y:number[],z:number[]}`。`quality` 包含 `sequenceGaps`、`crcErrors`、`bufferDrops`、`ignoredBytes`、`drainSequenceGaps`、`drainCrcErrors`。前端要求全部为零，三个轴各有 1024 个有限样本才绘制和计算 FFT。服务必须先根据扫描布局解析 buffer，验证逐包/样本序号并切出单批；仅有驱动窗口总计数不够证明这一个批次完整。配置修改使旧批失去当前适用性时清空；仅进入交替的特征阶段可保留最近完整批，但保留原始时间与采样率。

以下通用设置写入任务仍是后续契约，当前 C++ 服务返回 501；声音触发使用前述独立的五字段请求，不套用此设置示例：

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

前端约每 700ms 查询任务。HTTP 单次请求超时仍为 10 秒，底层任务可以超过 8 秒乃至当前采集窗口；浏览器请求取消不能取消已受理的硬件任务。任务查询必须校验 `sensorId`，按接口隔离。未来设置写入只有在读回确认后才标记 `succeeded`、提升 revision，并同步 `/snapshot` 中相应配置和模型兼容性；声音采集则在触发、完整数据及恢复全部通过后成功，保持 revision 不变。读回失败时不能断言硬件一定没有改变，应返回明确失败/待确认说明，更新服务缓存后供用户核对。采样率、模式及特征布局修改还需协调旧模型、缓存和数据流，不能只改一个 sysfs 字符串。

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

完整类型见 `frontend/src/support/types.ts`，接线见 `frontend/src/api/http.ts`。提交必填 `deviceId / assistance / clientRequestId`，其中 `assistance` 是 `remote_console / contact`。`deviceId` 来自设备服务，不是客户浏览器生成；后端根据可信本机配置绑定并核对，不能直接信任客户端任意填写的目标编号。幂等范围按设备确定，不能要求客户先有账号。

`SupportTicket` 除工单处理与通知状态外，包含 `deviceId / assistance / remote`。工单登记、通知送达、人员接单、连接建立是不同状态。`remote: null` 表示尚无会话邀请；会话中明确绑定终端、申请、技术人员、网页范围、操作权限和到期时间。

每台终端同时最多一个未结束申请。相同 `clientRequestId` 和相同内容重试返回原申请；相同键不同内容或已有其他未结束申请返回 409，已有申请可通过 current 接口恢复。身份不可确认时前端禁止提交；返回的终端/会话归属不匹配时拒绝采用。

联系人最多 60 字、联系方式最多 120 字，问题描述 5–2000 字。用户可取消附带状态摘要，`diagnostics` 此时省略；终端编号仍为申请的必要信息。状态摘要来自最近设备快照，不表示重新执行 IIO 读回。

终端身份注册、跨网络路由、会话字段示例、权限撤销、设备端执行约束和演示边界详见 [无客户账号的终端远程协助](REMOTE_ASSISTANCE.md)。

## 运行状态、事件与第一条真实链路（本轮增补）

`frontend/src/runtime.ts` 是页面状态的统一入口：配置、连接、采集、监测、诊断独立。`monitoring` 仅表示已启用，不等于有有效报告；未提供分类报告时等待有效结果，不从 RMS 自行推断故障。严重程度 `critical > warning > normal`，未知或缺失测点不能使整机被标为正常；已有有效异常优先显示。

可选 `Sensor.connection = online / offline / unknown`、`acquisition = idle / collecting / waiting / error`、`monitoringState = disabled / enabled / paused / unavailable` 及 `acquisitionReason?` 由服务提供。未提供采集状态时仅根据最近路线时间表达“采集中 / 等待批次”，不代表连续采样验证。`validForMs` 作用于诊断输入与报告，不使用轮询时刻给旧采集结果续期。

`Alarm.condition? = active / recovered / unknown` 与 `acknowledged` 独立；可选 `firstAt / lastAt / recoveredAt / severity / occurrences / note`。旧响应未提供恢复状态时显示未知，不因确认已查看就认为异常已恢复。后续后端按稳定事件 ID 聚合重复触发，不能随快照轮询不断新建事件。

`SensorCapability.channels?` 提供 `{ key, label, unit }[]`，`features?` 提供 `rawWaveform / featureHistory / soundFeatures` 开关；这些字段为后续能力协商预留；当前仍按已知遥测型号的白名单解释特征。未来新增型号需要明确元数据和服务能力，不能凭型号名称猜测声音或波形能力。

### 待与 C++ 共同落地的命令契约

- 机器、测点、传感器、端口分别使用稳定标识；当前传感器配置含 `machineId / point / port`，不把端口索引当作长期身份，也不约定未来总线只能挂一只设备。
- `at` 为数据采集或报告输入时间，`receivedAt` 为服务聚合时间，浏览器更新时间不写回采集时间。时钟同步、有效期与允许偏差在真实采集策略中确定。
- 普通配置提交携带当前 `revision`，冲突用 HTTP 409、`code: "revision_conflict"`、可理解的 `message`，服务不能覆盖过期修改。IIO 继续使用 `expectedRevision`，普通配置修订和遥测修订的关联由服务明确。
- 创建长任务建议请求 `{ clientRequestId, sensorId, mode, expectedRevision? }`，键在点击确认时生成，重试同一意图保留该键；响应任务应回显该键并提供 ID。建议 `GET /learning?clientRequestId=...` 查询已受理任务。**这两项是待实现契约，当前适配层未调用新查询接口**，不能宣称超时后可安全重复创建。页面会提示超时结果未知。
- 受理 / 排队不等于运行，取消请求不等于最终取消。浏览器停止等待、关闭或断网不停止设备任务。真实任务状态、失败原因、重试能力及产物 ID 由服务持久保存并在快照恢复；页面不生成质量分数或评估指标。
- 历史接口建议请求 `{ sensorId, from, to, maxPoints, cursor? }`，返回 `{ samples, nextCursor?, source, units }`，由服务限制窗口 / 点数 / 页长。当前尚未调用该接口；当前批次导出只导出画面已有数据，不冒充历史存储。

后端起步先完成：发现一只真实传感器 → 唯一采集服务缓存一个有效值或批次 → `/snapshot`、`/sensors/:id/telemetry` 显示 → 断连正确提示。高频采集和串口由设备服务持有，不为每张图独立读取 IIO；配置、推理、训练和云平台之后逐步接入。

遥测容器在进入响应式页面前验证映射、属性值与特征结构；空值保留 null。过大响应（超过 1000 份特征）拒绝，合法响应只保留最新 120 份进入绘图缓存。配置任务附带的读回快照使用同样的验证。
