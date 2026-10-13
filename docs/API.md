# C++ 后端接入草案

状态：前端已实现模拟服务与 HTTP 适配层，C++ 服务尚未接入。此文档用于联调讨论，不固定 C++ 网络库、模型运行时或数据库。

## 通用约定

- API 前缀 `/api/v1`，JSON 使用 UTF-8；时间使用带时区的 ISO 8601 字符串；页面按北京时间显示。
- `sensor.id` 为稳定传感器配置标识，`port` 为机壳上可识别的 RS485 标签。型号由用户指定，测试连接只验证通信，不代表自动识别了型号。
- 当前适配层通过 `GET /snapshot` 每 3 秒获取统一快照。未来可以在 `EdgeApi.subscribe()` 中改为 WebSocket/SSE，不要求页面组件直接处理传输协议。
- 修改类接口成功后返回完整 `Snapshot`，供页面立即刷新。通信测试返回独立结果。响应状态为 2xx，错误使用 4xx/5xx 和 `{ "message": "可理解的错误说明" }`。
- HTTP 请求超时 10 秒，后台长任务应尽快返回任务记录，不能让页面等到训练结束。
- 同源部署优先。跨域调试需要服务端授权对应 origin；正式认证与访问控制待后端方案确定。

## 当前页面使用的接口

| 方法 | 路径                      | 请求                                                              | 成功响应                                |
| ---- | ------------------------- | ----------------------------------------------------------------- | --------------------------------------- |
| GET  | `/snapshot`               | 无                                                                | `Snapshot`                              |
| PUT  | `/sensors/:id/config`     | `SensorConfig`                                                    | `Snapshot`                              |
| POST | `/sensors/:id/test`       | `SensorConfig`                                                    | `{ success: boolean, message: string }` |
| POST | `/sensors/:id/monitoring` | `{ enabled: boolean }`                                            | `Snapshot`                              |
| POST | `/learning`               | `{ sensorId, mode }`                                              | `Snapshot`，包含新任务                  |
| POST | `/learning/:id/cancel`    | `{}`                                                              | `Snapshot`                              |
| POST | `/sensors/:id/models`     | `{ route: "raw" \| "feature", source: "generic" \| "dedicated" }` | `Snapshot`                              |
| POST | `/machines`               | `Machine`，新建时 `id` 为空                                       | `Snapshot`                              |
| POST | `/diagnostics`            | `DiagnosticTask`，新建时 `id` 为空                                | `Snapshot`                              |
| POST | `/alarms/:id/acknowledge` | `{}`                                                              | `Snapshot`                              |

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

## 正常工况学习

用户确认机器处于正常工况后开始。选择 `alternating` 时分别训练两个模型，不合并为单个模型。模拟版本约 30 秒演示完成，真实训练耗时和进度由后端决定。

当前 `LearningJob` 保存任务 ID、传感器、模式、采样率、开始时间、进度以及 `running / completed / cancelled`。阶段按模拟进度推导；真实接入时需要扩展明确阶段、两条路线的独立进度、失败状态、错误码、数据质量、模型产物 ID 和评估结果。

开始学习和取消学习不覆盖已有模型。完成后由用户启用新模型。生产双模型启用应有一致性处理：一条模型失败时保留旧配置，不能静默宣称双模式已就绪。

## 多传感器

`DiagnosticTask.strategy = aggregate` 表示每个传感器分别诊断后汇总。任务明确指定机器和传感器 ID，不默认把所有传感器合并。

`joint` 表示多个测点共同输入一个模型，目前入口保留且禁用。启用需要扩展任务数据契约及训练页面，不能仅把 `jointAvailable` 改为 true；需同时明确时钟、采样同步、缺失通道、参与测点变化及训练数据对齐等后端能力。

## 演示与真实环境边界

默认 `mock` 模式在浏览器内运行模拟定时器，数据保存在 localStorage，关闭页面即停止。刷新时未完成的学习标记为取消，防止伪装成后台仍在训练。

`http` 模式由 HTTP 适配器读取服务数据，连接失败不回退演示。当前趋势组件仍是显式标记的示例趋势，真实历史波形接口及模型导入接口待设计，不应用它表示真实设备波形。

当前未提供 C++ 代码，也没有真实训练程序、传感器通信、NPU 加速、身份认证或固件更新。任何真实设备写入前都需要完成后端的参数和模型兼容性校验。
